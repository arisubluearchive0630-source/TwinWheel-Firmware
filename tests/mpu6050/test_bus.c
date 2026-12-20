#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include "ti_msp_dl_config.h"
#include "Runtime/Universal/IIC.h"
#include "Runtime/Universal/delay_us.h"

#define SDA DL_GPIO_PIN_22
#define SCL DL_GPIO_PIN_21

static uint32_t released; /* 主机当前释放的引脚 */
static unsigned clocks; /* 全部 SCL 上升沿，包括 STOP 准备阶段 */
static unsigned transactionClocks; /* 最近一次 START 之后的时钟数 */
static unsigned stops; /* SCL 高时释放 SDA 的次数 */
static unsigned releaseAfter; /* 模拟从机补多少拍后松开 SDA */
static unsigned stretchAt; /* 从机在哪一拍持续拉低 SCL */
static unsigned elapsedUs; /* 虚拟计时器，单位 µs */
static bool active; /* 是否在 START 与 STOP 之间 */
static bool holdOnRestart; /* 是否在重复起始时拉低 SDA */

/**
 * 用途　让总线测试按微秒计时。
 * 实现　将请求时间累加到 elapsedUs。
 * 功能　推进虚拟时钟。
 * 限制　不模拟中断和实际等待。
 * 输入　us 为 uint16_t 微秒数，0 表示不延时。
 * 输出　无返回值。
 */
void delay_us(uint16_t us)
{
    elapsedUs += us;
}

/**
 * 用途　检验等待 SCL 超时能否跨越计数器回绕。
 * 实现　从 65500 µs 起算，每次读取推进 1 µs。
 * 功能　更新虚拟时间，使轮询能够结束。
 * 限制　单例超过 5000 µs 会触发断言。
 * 输入　无参数。
 * 输出　uint16_t 微秒时间戳，按 65536 回绕。
 */
uint16_t micros(void)
{
    assert(elapsedUs < 5000U);
    return (uint16_t)(65500U + elapsedUs++);
}

/**
 * 用途　模拟开漏输出释放，核对补钟和 STOP 次数。
 * 实现　比较释放前后的引脚状态，分别识别 SCL 上升和 SCL 高时的 SDA 上升。
 * 功能　更新主机引脚掩码和计数，遇到 STOP 标记事务结束。
 * 限制　仅统计主机动作，不模拟电气上升时间。
 * 输入　pins 为 uint32_t 掩码，可包含 SDA、SCL 或两者。
 * 输出　无返回值。
 */
void ReleasePins(uint32_t pins)
{
    if ((pins & SCL) && !(released & SCL)) {
        ++clocks;
        if (active) {
            ++transactionClocks;
        }
    }
    if ((pins & SDA) && !(released & SDA) && (released & SCL)) {
        ++stops;
        active = false;
    }
    released |= pins;
}

/**
 * 用途　模拟主机拉低线路并判断事务起点。
 * 实现　SCL 为高且主机拉低 SDA 时识别 START。
 * 功能　记录低电平，遇到 START 重置本事务的时钟计数。
 * 限制　只处理当前单主机的引脚动作。
 * 输入　pins 为 uint32_t 引脚掩码，可包含 SDA 和 SCL。
 * 输出　无返回值。
 */
void PullLow(uint32_t pins)
{
    if ((pins & SDA) && (released & SCL)) {
        active = true;
        transactionClocks = 0;
    }
    released &= ~pins;
}

/**
 * 用途　为驱动提供可控的线路反馈。
 * 实现　根据 SCL 拍数和事务阶段模拟从机占线、拉伸和应答。
 * 功能　向轮询代码呈现模拟电平，不改动计数。
 * 限制　每次只读一根线，覆盖写事务和重复起始故障，不生成读数据。
 * 输入　pins 为 SDA 或 SCL 的 uint32_t 掩码。
 * 输出　uint32_t，低电平为 0，高电平为对应掩码。
 */
uint32_t ReadPins(uint32_t pins)
{
    if (pins == SCL && clocks == stretchAt) {
        return 0U;
    }
    if (pins == SDA) {
        const bool awaitingClock = clocks < releaseAfter; /* 从机仍在等补钟 */
        const bool acknowledge = active && transactionClocks % 9U == 0U; /* 第九拍应答 */
        if (awaitingClock || acknowledge) {
            return 0U;
        }
        if (holdOnRestart && active && transactionClocks == 19U) {
            return 0U;
        }
    }
    return pins & released;
}

/**
 * 用途　隔离各个总线恢复测试。
 * 实现　重置主机引脚、计数器和故障开关，再调用 IIC_Init。
 * 功能　从两线释放状态开始，按指定拍数模拟从机占用 SDA。
 * 限制　超过九拍时，当前恢复尝试无法释放 SDA。
 * 输入　requiredClocks 为无符号补钟次数，0 表示总线空闲。
 * 输出　无返回值。
 */
static void ResetBus(unsigned requiredClocks)
{
    released = SCL | SDA;
    active = false;
    holdOnRestart = false;
    elapsedUs = 0U;
    clocks = 0U;
    transactionClocks = 0U;
    stops = 0U;
    releaseAfter = requiredClocks;
    stretchAt = UINT32_MAX; /* 默认不拉伸 SCL */
    IIC_Init();
}

int main(void)
{
    /* count 覆盖总线已空闲以及第 1 到第 9 拍释放 */
    for (unsigned count = 0; count <= 9U; ++count) {
        ResetBus(count);
        assert(IIC_WriteRegister(0x68U, 0x6BU, 0U) == IIC_OK);
        assert(stops == (count == 0U ? 1U : 2U));
        assert(clocks == count + stops + 27U);
        assert(released == (SCL | SDA));
    }
    ResetBus(10U);
    assert(IIC_WriteRegister(0x68U, 0x6BU, 0U) == IIC_BUS_BUSY);
    assert(clocks == 9U && released == (SCL | SDA));

    ResetBus(0U);
    stretchAt = 0U; /* SCL 一直为低，不应尝试清总线 */
    assert(IIC_WriteRegister(0x68U, 0x6BU, 0U) == IIC_CLOCK_TIMEOUT);
    assert(elapsedUs >= 1000U && clocks == 0U && released == (SCL | SDA));

    ResetBus(4U);
    stretchAt = 2U;
    assert(IIC_WriteRegister(0x68U, 0x6BU, 0U) == IIC_CLOCK_TIMEOUT);
    assert(elapsedUs >= 1000U && clocks == 2U && released == (SCL | SDA));

    ResetBus(0U);
    holdOnRestart = true;
    uint8_t data = 0x55U; /* 失败时不得写入接收区 */
    assert(IIC_ReadRegisters(0x68U, 0x3AU, &data, 1U) == IIC_BUS_BUSY);
    assert(data == 0x55U && clocks == 20U && stops == 1U);
    puts("PASS IIC: idle, release on 1..9, SDA stuck, SCL timeout, repeated START");
    return 0;
}
