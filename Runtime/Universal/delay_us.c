#include "delay_us.h"
#include "ti_msp_dl_config.h"
uint16_t micros(void)
{
    return DL_TimerA_getTimerCount(TIMER_us_INST);
}
void delay_us(uint16_t us)
{
    uint16_t start = micros();

    while ((uint16_t)(micros() - start) < us);
}