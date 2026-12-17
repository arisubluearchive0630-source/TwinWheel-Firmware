#include "delay_us.h"
#include "ti_msp_dl_config.h"

/**
 * @brief 读取供 I²C 短延时使用的硬件时间戳。
 * @details 直接读取由 SysConfig 启动的 1 MHz TIMA0。计数值每 65.536 ms
 *          回绕一次。须在 SYSCFG_DL_init() 之后且定时器运行时调用。无参数。
 * @return 当前 16 位计数值，每个计数为 1 µs。
 */
uint16_t micros(void)
{
    return DL_TimerA_getTimerCount(TIMER_us_INST);
}

/**
 * @brief 为 I²C 时序提供短暂的阻塞等待。
 * @details 轮询 TIMA0 并用 16 位无符号差值计算经过的微秒数，
 *          跨过计数器回绕点时仍可计算差值。须先启动定时器，
 *          停表可能导致等待无法结束；长时间抢占可能错过目标计数。
 * @param us 等待的微秒数，类型为 uint16_t。0 立即返回，无默认值。
 *           用于远短于 65.536 ms 回绕周期的延时。
 * @return 无。
 */
void delay_us(uint16_t us)
{
    const uint16_t start = micros();

    while ((uint16_t)(micros() - start) < us) {
        /* 等待硬件计数达到目标。 */
    }
}
