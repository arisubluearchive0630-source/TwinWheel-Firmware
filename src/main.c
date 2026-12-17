#include "ti_msp_dl_config.h"
#include "../Runtime/Universal/delay_us.h"
/* This results in approximately 0.5s of delay assuming 32MHz CPU_CLK */
#define DELAY (16000000)
int main(void)
{
    /* Power on GPIO, initialize pins as digital outputs */
    SYSCFG_DL_init();
    DL_Timer_startCounter(TIMER_us_INST);//启动定时器
    while (1) {
        
    }
}
