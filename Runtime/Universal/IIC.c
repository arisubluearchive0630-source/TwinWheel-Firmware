#include "IIC.h"
#include "delay_us.h"
#include "ti_msp_dl_config.h"
#include <stdbool.h>

#define SDA DL_GPIO_PIN_22
#define SCL DL_GPIO_PIN_21
#define HALF_PERIOD_US 5U
#define CLOCK_TIMEOUT_US 1000U

/**
 * @brief 初始化软件 IIC，无参数。PA22、PA21 均需外接上拉到 3.3 V。
 * @details 保留输入采样，开启 HIZ1 硬件开漏。写 0 拉低，写 1 释放。
 *          此处不检查线路，首次传输时检查。依赖运行中的 TIMA0。
 * @return 无。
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
 * @brief 释放时钟并等待从机结束时钟拉伸，无参数。
 * @details 轮询引脚实际电平，超时后保持释放。计时依赖 TIMA0。
 * @return SCL 升高返回 IIC_OK，持续低电平返回 IIC_CLOCK_TIMEOUT。
 */
static IIC_Status ReleaseClock(void)
{
    DL_GPIO_setPins(GPIOA, SCL);
    const uint16_t start = micros(); /* 等待开始时间，单位 µs */
    while (DL_GPIO_readPins(GPIOA, SCL) == 0U) {
        if ((uint16_t)(micros() - start) >= CLOCK_TIMEOUT_US) {
            return IIC_CLOCK_TIMEOUT;
        }
    }
    delay_us(HALF_PERIOD_US);
    return IIC_OK;
}

/**
 * @brief 产生起始或重复起始条件，无参数。
 * @details 释放两线，确认空闲后在 SCL 高时拉低 SDA，再拉低 SCL。
 * @return 成功返回 IIC_OK，线路未释放返回时钟超时或总线忙。
 */
static IIC_Status Start(void)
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
 * @brief 结束已启动的事务，在 SCL 高时释放 SDA，超时也释放两线。
 * @param status 事务结果，优先保留首次错误。
 * @return 原错误或停止阶段的时钟超时、总线忙，正常返回 IIC_OK。
 */
static IIC_Status Stop(IIC_Status status)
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
 * @brief 传输一位，在时钟低时设置数据，高时采样，结束时拉低时钟。
 * @param releaseData true 释放 SDA 以发送 1 或接收，false 发送 0。
 * @param[out] high 接收的电平，可传 NULL 忽略。超时时不写入。
 * @return IIC_OK 或 IIC_CLOCK_TIMEOUT，失败后调用方须结束事务。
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
 * @brief 高位先发，第九拍释放 SDA 并检查从机应答。
 * @param value 待发送的一个字节。
 * @return IIC_OK、IIC_NACK 或时钟超时，失败时停止发送。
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
 * @brief 高位先收，完成第九拍应答后才交付字节。
 * @param[out] value 有效的单字节接收地址。
 * @param last 最后一个字节发 NACK，其余发 ACK。
 * @return IIC_OK 或时钟超时，超时不修改输出。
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
 * @brief 启动事务并写入寄存器指针，供读写共用。失败时结束已启动的事务。
 * @param address 7 位从机地址。
 * @param reg 8 位寄存器号。
 * @return IIC_OK 表示总线仍由主机占用，否则返回参数或通信错误。
 */
static IIC_Status SelectRegister(uint8_t address, uint8_t reg)
{
    if (address > 0x7FU) {
        return IIC_INVALID_ARGUMENT;
    }
    IIC_Status status = Start(); /* 跟踪寻址和寄存器选择结果 */
    if (status != IIC_OK) {
        return status;
    }
    status = SendByte((uint8_t)(address << 1));
    if (status == IIC_OK) {
        status = SendByte(reg);
    }
    return status == IIC_OK ? IIC_OK : Stop(status);
}

/**
 * @brief 选中寄存器，写入一个字节后发送停止条件。
 * @param address 7 位从机地址。
 * @param reg 8 位寄存器号。
 * @param value 要写入的原始字节。
 * @return IIC_OK 或首个参数、通信错误。停止失败时写入可能已生效。
 */
IIC_Status IIC_WriteRegister(uint8_t address, uint8_t reg, uint8_t value)
{
    return IIC_WriteRegisters(address, reg, &value, 1U);
}

/**
 * @brief 在一次事务中顺序写入多个寄存器，每字节检查应答，最后发送停止条件。
 * @param address 7 位从机地址。
 * @param reg 起始寄存器号，从机须支持地址自动递增。
 * @param[in] buffer 至少 length 字节的非空数据区。
 * @param length 写入字节数，必须大于零。
 * @return IIC_OK 或首个参数、通信错误。已写入的寄存器不会回滚。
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
    return Stop(status);
}

/**
 * @brief 写寄存器指针后重复起始，连续接收，末字节发送 NACK 并停止。
 * @param address 7 位从机地址。
 * @param reg 起始寄存器号，自动递增由从机提供。
 * @param[out] buffer 至少 length 字节，失败时可能已写入部分数据。
 * @param length 读取字节数，必须大于零。
 * @return IIC_OK 或首个参数、通信错误。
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
    status = Start();
    if (status == IIC_OK) {
        status = SendByte((uint8_t)((address << 1) | 1U));
    }
    /* index 指向下一个接收字节 */
    for (size_t index = 0; index < length && status == IIC_OK; ++index) {
        status = ReceiveByte(&buffer[index], index == length - 1U);
    }
    return Stop(status);
}
