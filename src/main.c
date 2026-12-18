#include "ti_msp_dl_config.h"
#include "../Runtime/Universal/delay_us.h"
#include "../Runtime/Universal/uart_printf.h"
#include <math.h>
/* 仅在本文件中使用 printf 调用串口打印函数。 */
#define printf(...) UART_Printf(__VA_ARGS__)
int time = 0;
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

    SYSCFG_DL_init();
    double x = 0;
    float multiplier=0.01;
    while (1)
    {
        x += 0.01*multiplier;
        multiplier+=0.01;
        printf("%f,%f\r\n", 200*sinf(x*2),x);
    }
}
