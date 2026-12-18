#include "ti_msp_dl_config.h"
#include "../Runtime/Universal/delay_us.h"
#include "../Runtime/Universal/uart_printf.h"

/* 仅在本文件中使用 printf 调用串口打印函数。 */
#define printf(...) UART_Printf(__VA_ARGS__)

/**
 * @brief 在 PB2 上临时测试呼吸灯。
 * @details 通过 TIMA0 提供的短延时产生软件 PWM。外层 for 逐级提高再降低
 *          占空比，内层 for 在每一级输出多个 PWM 周期，让亮度反复渐亮、渐暗。
 *          假定 LED 高电平点亮。GPIO 操作和中断会给 PWM 周期带来额外开销。
 *          每轮呼吸结束后通过串口发送一行 Hello world。
 *          无参数。持续运行，无返回值。
 */
int main(void)
{
    const uint16_t pwmPeriodUs = 1000U;
    const uint16_t brightnessSteps = 100U;
    const uint16_t periodsPerStep = 10U;

    SYSCFG_DL_init();

    while (1) {
        for (uint16_t step = 0U; step < 2U * brightnessSteps; ++step) {
            /* 后半段反向计算亮度。两个端点分别产生常灭和常亮。 */
            const uint16_t dutyStep = step <= brightnessSteps
                ? step
                : 2U * brightnessSteps - step;
            const uint16_t onTimeUs = pwmPeriodUs * dutyStep / brightnessSteps;
            const uint16_t offTimeUs = pwmPeriodUs - onTimeUs;

            for (uint16_t period = 0U; period < periodsPerStep; ++period) {
                if (onTimeUs > 0U) {
                    DL_GPIO_setPins(GPIO_LEDs_PORT, GPIO_LEDs_PIN_LED_B2_PIN);
                    delay_us(onTimeUs);
                }
                if (offTimeUs > 0U) {
                    DL_GPIO_clearPins(GPIO_LEDs_PORT, GPIO_LEDs_PIN_LED_B2_PIN);
                    delay_us(offTimeUs);
                }
            }
        }
        printf("%s\r\n", "Hello world");
    }
}
