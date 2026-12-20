#include "IIC.h"
#include "delay_us.h"
#include "ti_msp_dl_config.h"
#include <stdbool.h>

#define SDA DL_GPIO_PIN_22
#define SCL DL_GPIO_PIN_21
#define HALF_PERIOD_US 5U
#define CLOCK_TIMEOUT_US 1000U
#define BUS_CLEAR_CLOCKS 9U

/**
 * 用途　系统初始化后启用 PA21、PA22 上的单主机软件 IIC。
 * 实现　先禁用输出并预置高电平，再打开输入采样和 HIZ1 硬件开漏，最后使能输出。
 * 功能　释放 PA21 (SCL) 和 PA22 (SDA)，写 0 拉低，写 1 释放。
 * 限制　两线都需要外部 3.3 V 上拉。初始化不检测总线，后续传输依赖运行中的 TIMA0。
 * 输入　无参数，须先调用 SYSCFG_DL_init。
 * 输出　无返回值，线路异常由首次传输报告。
 */
void IIC_Init(void)
{
    DL_GPIO_disableOutput(GPIOA, SDA | SCL);
    DL_GPIO_setPins(GPIOA, SDA | SCL); /* 预置释放状态，避免使能时拉低总线 */
    DL_GPIO_initDigitalInput(IOMUX_PINCM47); /* PA22 SDA */
    DL_GPIO_initDigitalInput(IOMUX_PINCM46); /* PA21 SCL */
    DL_GPIO_enableHiZ(IOMUX_PINCM47);
    DL_GPIO_enableHiZ(IOMUX_PINCM46);
    DL_GPIO_enableOutput(GPIOA, SDA | SCL);
}

/**
 * 用途　每次需要 SCL 变高时等待从机结束时钟拉伸。
 * 实现　释放 SCL，用 TIMA0 的 16 位微秒差值轮询实际电平，变高后维持半个周期。
 * 功能　返回时主机保持 SCL 释放，不改变 SDA。
 * 限制　超时依赖 TIMA0 正常运行。SCL 持续为低时，等待上限为 1000 µs。
 * 输入　无参数。
 * 输出　IIC_Status，时钟成功升高为 IIC_OK，超时为 IIC_CLOCK_TIMEOUT。
 */
static IIC_Status ReleaseClock(void)
{
    DL_GPIO_setPins(GPIOA, SCL);
    const uint16_t startUs = micros(); /* 等待开始时间，单位 µs */
    while (DL_GPIO_readPins(GPIOA, SCL) == 0U) {
        if ((uint16_t)(micros() - startUs) >= CLOCK_TIMEOUT_US) {
            return IIC_CLOCK_TIMEOUT;
        }
    }
    delay_us(HALF_PERIOD_US);
    return IIC_OK;
}

/**
 * 用途　开始新事务，或在选中寄存器后发出重复起始条件。
 * 实现　释放 SDA 和 SCL，在 SCL 为高时检查 SDA，随后依次拉低 SDA 和 SCL。
 * 功能　成功后两线为低，可发送地址。失败时主机保持两线释放。
 * 限制　此处不清总线，避免重复起始失败时向未完成的事务补发时钟。
 * 输入　无参数。
 * 输出　IIC_Status，成功为 IIC_OK，SCL 超时为 IIC_CLOCK_TIMEOUT，SDA 仍低为 IIC_BUS_BUSY。
 */
static IIC_Status SendStart(void)
{
    DL_GPIO_setPins(GPIOA, SDA);
    delay_us(HALF_PERIOD_US);
    IIC_Status status = ReleaseClock(); /* 检查时钟能否升高 */
    if (status != IIC_OK) {
        return status;
    }
    if (DL_GPIO_readPins(GPIOA, SDA) == 0U) {
        return IIC_BUS_BUSY;
    }
    DL_GPIO_clearPins(GPIOA, SDA);
    delay_us(HALF_PERIOD_US);
    DL_GPIO_clearPins(GPIOA, SCL);
    return IIC_OK;
}

/**
 * 用途　结束已启动的事务，或在从机释放 SDA 后结束总线恢复。
 * 实现　先拉低 SCL 和 SDA，再释放 SCL，最后释放 SDA 并检查其电平。
 * 功能　即使时钟拉伸超时，主机也会释放两条线。
 * 限制　先前的传输错误优先于停止阶段的错误，停止失败不回滚已发出的写操作。
 * 输入　status 是本次传输的 IIC_Status，正常结束时传 IIC_OK。
 * 输出　IIC_Status，保留首个错误。无先前错误时返回 IIC_OK、IIC_CLOCK_TIMEOUT 或 IIC_BUS_BUSY。
 */
static IIC_Status SendStop(IIC_Status status)
{
    DL_GPIO_clearPins(GPIOA, SCL);
    delay_us(HALF_PERIOD_US);
    DL_GPIO_clearPins(GPIOA, SDA);
    delay_us(HALF_PERIOD_US);
    IIC_Status clockStatus = ReleaseClock(); /* 停止阶段的时钟状态 */
    DL_GPIO_setPins(GPIOA, SDA);
    delay_us(HALF_PERIOD_US);
    if (status != IIC_OK) {
        return status;
    }
    if (clockStatus != IIC_OK) {
        return clockStatus;
    }
    return DL_GPIO_readPins(GPIOA, SDA) ? IIC_OK : IIC_BUS_BUSY;
}

/**
 * 用途　主控复位打断读事务后，帮助等待时钟的从机释放 SDA。
 * 实现　保持 SDA 释放，最多补九拍，每拍等待 SCL 实际变高。SDA 释放后发 STOP 并复查。
 * 功能　退出时主机释放两线，不重放地址或数据。
 * 限制　只适用于单主机且首次 START 检测到 SCL 高、SDA 低的情况，无法消除持续拉低的硬件故障。
 * 输入　无参数。
 * 输出　IIC_Status，恢复成功为 IIC_OK，时钟超时为 IIC_CLOCK_TIMEOUT，SDA 仍低为 IIC_BUS_BUSY。
 */
static IIC_Status ClearStuckBus(void)
{
    /* pulse 统计已补发的时钟，故障时限制单次恢复耗时 */
    for (unsigned pulse = 0; pulse < BUS_CLEAR_CLOCKS; ++pulse) {
        DL_GPIO_clearPins(GPIOA, SCL);
        delay_us(HALF_PERIOD_US);
        IIC_Status status = ReleaseClock(); /* 等待本拍的实际高电平 */
        if (status != IIC_OK) {
            return status;
        }
        if (DL_GPIO_readPins(GPIOA, SDA) != 0U) {
            return SendStop(IIC_OK);
        }
    }
    return IIC_BUS_BUSY;
}

/**
 * 用途　为发送、接收以及应答阶段产生一个时钟。
 * 实现　SCL 低时设置 SDA，高时按需读取 SDA，最后拉低 SCL。
 * 功能　成功时将采样电平写入可选输出，超时时不修改输出。
 * 限制　进入时须处于时钟低电平阶段，时钟超时后由上层结束事务。
 * 输入　releaseData 为 true 时释放 SDA，为 false 时拉低。high 为可写 bool 指针，传 NULL 跳过采样。
 * 输出　IIC_Status，成功为 IIC_OK，时钟超时为 IIC_CLOCK_TIMEOUT。
 */
static IIC_Status TransferBit(bool releaseData, bool *high)
{
    if (releaseData) {
        DL_GPIO_setPins(GPIOA, SDA);
    } else {
        DL_GPIO_clearPins(GPIOA, SDA);
    }
    delay_us(HALF_PERIOD_US);
    IIC_Status status = ReleaseClock(); /* 当前位的时钟状态 */
    if (status == IIC_OK && high != NULL) {
        *high = DL_GPIO_readPins(GPIOA, SDA) != 0U;
    }
    DL_GPIO_clearPins(GPIOA, SCL);
    return status;
}

/**
 * 用途　在写事务中发送从机地址、寄存器号或数据。
 * 实现　从最高位开始逐位发送，第九拍释放 SDA 并读取从机应答。
 * 功能　成功时已发送一个完整字节并收到 ACK，返回时 SCL 为低。
 * 限制　时钟超时立即返回，未应答时由上层决定如何结束事务。
 * 输入　value 是一个 uint8_t 字节，范围 0 至 255。
 * 输出　IIC_Status，成功为 IIC_OK，未应答为 IIC_NACK，超时为 IIC_CLOCK_TIMEOUT。
 */
static IIC_Status SendByte(uint8_t value)
{
    /* mask 从最高位依次选取发送位 */
    for (uint8_t mask = 0x80U; mask != 0U; mask >>= 1) {
        IIC_Status status = TransferBit((value & mask) != 0U, NULL); /* 位发送结果 */
        if (status != IIC_OK) {
            return status;
        }
    }
    bool nack = false; /* 第九拍高电平表示无应答 */
    IIC_Status status = TransferBit(true, &nack); /* 应答采样结果 */
    if (status != IIC_OK) {
        return status;
    }
    return nack ? IIC_NACK : IIC_OK;
}

/**
 * 用途　在连续读事务中接收一个字节并通知从机是否继续。
 * 实现　从最高位开始采样八拍，第九拍发送 ACK，末字节发送 NACK。
 * 功能　第九拍成功后才写入接收区，返回时 SCL 为低。
 * 限制　不校验接收地址，任一拍超时均保留原输出值。
 * 输入　value 指向一个可写 uint8_t。last 为 true 表示这是最后一个字节。
 * 输出　IIC_Status，成功为 IIC_OK，超时为 IIC_CLOCK_TIMEOUT。
 */
static IIC_Status ReceiveByte(uint8_t *value, bool last)
{
    uint8_t byte = 0U; /* 累积已接收的数据位 */
    /* bit 记录已采样的位数 */
    for (unsigned bit = 0; bit < 8U; ++bit) {
        bool high = false; /* 当前数据位电平 */
        IIC_Status status = TransferBit(true, &high); /* 采样结果 */
        if (status != IIC_OK) {
            return status;
        }
        byte = (uint8_t)((byte << 1) | high);
    }
    IIC_Status status = TransferBit(last, NULL); /* 主机应答结果 */
    if (status == IIC_OK) {
        *value = byte;
    }
    return status;
}

/**
 * 用途　在读写数据前选中从机的起始寄存器。
 * 实现　校验地址，发 START、写地址和寄存器号。首次 START 遇到总线忙时清总线并重试一次。
 * 功能　成功后保持总线占用，供后续写入或重复起始使用。寻址失败时尝试发 STOP。
 * 限制　不会重放已发出的寄存器操作，重复起始也不触发补钟。
 * 输入　address 为未左移的 7 位地址 (0x00 至 0x7F)，reg 为 8 位寄存器号。
 * 输出　IIC_Status，成功为 IIC_OK，非法地址为 IIC_INVALID_ARGUMENT，其余返回首个总线错误。
 */
static IIC_Status SelectRegister(uint8_t address, uint8_t reg)
{
    if (address > 0x7FU) {
        return IIC_INVALID_ARGUMENT;
    }
    IIC_Status status = SendStart(); /* 跟踪起始、寻址和寄存器选择结果 */
    if (status == IIC_BUS_BUSY) {
        status = ClearStuckBus();
        if (status == IIC_OK) {
            status = SendStart();
        }
    }
    if (status != IIC_OK) {
        return status;
    }
    status = SendByte((uint8_t)(address << 1));
    if (status == IIC_OK) {
        status = SendByte(reg);
    }
    return status == IIC_OK ? IIC_OK : SendStop(status);
}

/**
 * 用途　写入一个配置寄存器。
 * 实现　将单字节地址和长度 1 传给 IIC_WriteRegisters，复用应答和停止处理。
 * 功能　成功时向目标寄存器写入一个字节并结束事务。
 * 限制　停止阶段失败时，寄存器写入可能已生效。
 * 输入　address 为 7 位地址，reg 和 value 分别为 8 位寄存器号和原始数据。
 * 输出　IIC_Status，成功为 IIC_OK，失败返回参数错误或首个总线错误。
 */
IIC_Status IIC_WriteRegister(uint8_t address, uint8_t reg, uint8_t value)
{
    return IIC_WriteRegisters(address, reg, &value, 1U);
}

/**
 * 用途　在同一事务中连续配置多个寄存器。
 * 实现　选中起始寄存器，按顺序逐字节发送并检查应答，结束时发 STOP。
 * 功能　从 buffer 读取 length 字节写到从机，不改动源缓冲区。
 * 限制　多字节写要求从机支持地址自增。遇错停止，已写入的字节不回滚。
 * 输入　address 为 7 位地址，reg 为 8 位寄存器号。buffer 指向至少 length 个可读字节，length 大于 0。
 * 输出　IIC_Status，成功为 IIC_OK，参数非法为 IIC_INVALID_ARGUMENT，其余返回首个总线错误。
 */
IIC_Status IIC_WriteRegisters(uint8_t address, uint8_t reg,
                              const uint8_t *buffer, size_t length)
{
    if (buffer == NULL || length == 0U) {
        return IIC_INVALID_ARGUMENT;
    }
    IIC_Status status = SelectRegister(address, reg); /* 跟踪写事务进度 */
    if (status != IIC_OK) {
        return status;
    }
    /* index 指向下一个待发送字节 */
    for (size_t index = 0; index < length; ++index) {
        status = SendByte(buffer[index]);
        if (status != IIC_OK) {
            break;
        }
    }
    return SendStop(status);
}

/**
 * 用途　在同一事务中读取连续寄存器，供传感器获取完整测量帧。
 * 实现　选中寄存器，发重复起始和读地址，按顺序接收字节，末字节发送 NACK 后发 STOP。
 * 功能　将已完成的字节依次写入 buffer。
 * 限制　多字节读要求从机支持地址自增。中途失败时 buffer 可能已更新部分字节。
 * 输入　address 为 7 位地址，reg 为 8 位寄存器号。buffer 指向至少 length 个可写字节，length 大于 0。
 * 输出　IIC_Status，成功为 IIC_OK，参数非法为 IIC_INVALID_ARGUMENT，其余返回首个总线错误。
 */
IIC_Status IIC_ReadRegisters(uint8_t address, uint8_t reg,
                             uint8_t *buffer, size_t length)
{
    if (buffer == NULL || length == 0U) {
        return IIC_INVALID_ARGUMENT;
    }
    IIC_Status status = SelectRegister(address, reg); /* 跟踪读事务进度 */
    if (status != IIC_OK) {
        return status;
    }
    /* 已选中寄存器，重复起始失败时只结束本次事务，不能中途补钟。 */
    status = SendStart();
    if (status == IIC_OK) {
        status = SendByte((uint8_t)((address << 1) | 1U));
    }
    /* index 指向下一个接收字节 */
    for (size_t index = 0; index < length && status == IIC_OK; ++index) {
        status = ReceiveByte(&buffer[index], index == length - 1U);
    }
    return SendStop(status);
}
