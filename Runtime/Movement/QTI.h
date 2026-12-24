#ifndef QTI_H
#define QTI_H

#include <stdint.h>
#include "ti_msp_dl_config.h"

#define QTI_CHANNEL_COUNT 8U

typedef struct
{
    GPIO_Regs *port; /* GPIOA 或 GPIOB */
    uint32_t pin;    /* 单个 DL_GPIO_PIN_n 掩码 */
} QTI_Pin;

typedef struct
{
    uint8_t QTI1;
    uint8_t QTI2;
    uint8_t QTI3;
    uint8_t QTI4;
    uint8_t QTI5;
    uint8_t QTI6;
    uint8_t QTI7;
    uint8_t QTI8;
} QTI_Data;

/* 在 SYSCFG_DL_init() 后传入八路配置，数组下标 0 对应 QTI1。 */
void QTI_Init(const QTI_Pin pins[QTI_CHANNEL_COUNT]);

/* 写入各路原始数字电平（0 或 1）。未初始化时保留原值。 */
void QTI_Decode(QTI_Data *result);

#endif
