#ifndef DELAY_US_H
#define DELAY_US_H
#include <stdint.h>

/* 读取 1 MHz TIMA0 的 16 位时间戳，每 65.536 ms 回绕。 */
uint16_t micros(void);

/* I²C 阻塞短延时，单位为微秒。调用前须通过 SYSCFG_DL_init() 启动 TIMA0。 */
void delay_us(uint16_t us);
#endif
