#ifndef TEST_MSP_DL_CONFIG_H
#define TEST_MSP_DL_CONFIG_H

/* 仅供主机测试，模拟板级寄存器和开漏引脚，不参与 TI 工程构建。 */
#include <stdint.h>

#define CPUCLK_FREQ 32000000U
#define SysTick_LOAD_RELOAD_Msk 0xFFFFFFU
#define SysTick_VAL_CURRENT_Msk 0xFFFFFFU
#define SysTick_CTRL_CLKSOURCE_Msk 4U
#define SysTick_CTRL_ENABLE_Msk 1U
#define SYSCFG_DL_init() ((void)0)
#define UART_CH340_INST 0
#define DL_UART_Main_transmitDataBlocking(port, byte) ReceiveChar(byte)
void ReceiveChar(uint8_t byte);

typedef struct {
    uint32_t LOAD, VAL, CTRL;
} TestSysTick;
extern TestSysTick testTicks;
#define SysTick (&testTicks)

#define DL_GPIO_PIN_21 (1U << 21)
#define DL_GPIO_PIN_22 (1U << 22)
#define GPIOA 0
#define DL_GPIO_disableOutput(port, pins) ((void)0)
#define DL_GPIO_enableOutput(port, pins) ((void)0)
#define DL_GPIO_initDigitalInput(pin) ((void)0)
#define DL_GPIO_enableHiZ(pin) ((void)0)
#define DL_GPIO_setPins(port, pins) ReleasePins(pins)
#define DL_GPIO_clearPins(port, pins) PullLow(pins)
#define DL_GPIO_readPins(port, pins) ReadPins(pins)

void ReleasePins(uint32_t pins);
void PullLow(uint32_t pins);
uint32_t ReadPins(uint32_t pins);

#endif
