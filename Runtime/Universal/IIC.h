#ifndef IIC_H
#define IIC_H

#include <stddef.h>
#include <stdint.h>

typedef enum
{
    IIC_OK = 0,
    IIC_INVALID_ARGUMENT, // 无效参数
    IIC_BUS_BUSY,         // 总线忙
    IIC_CLOCK_TIMEOUT,    // 时钟超时
    IIC_NACK,             // 未应答
    IIC_NOT_READY         // 设备已应答，尚无有效数据
} IIC_Status;

/* 单主机阻塞接口，须在 SYSCFG_DL_init() 后初始化，不支持并发调用。
 * 首次起始时若 SDA 被拉低，最多补九拍并尝试一次 STOP 恢复总线。 */
void IIC_Init(void);

/* address 为未左移的 7 位地址，reg 为 8 位寄存器号。 */
IIC_Status IIC_WriteRegister(uint8_t address, uint8_t reg, uint8_t value);

/* 从 reg 起连续写入 length 字节，从机须支持地址自动递增。 */
IIC_Status IIC_WriteRegisters(uint8_t address, uint8_t reg,
                              const uint8_t *buffer, size_t length);

/* 连读 length 字节。失败时 buffer 可能只更新了部分内容。 */
IIC_Status IIC_ReadRegisters(uint8_t address, uint8_t reg,
                             uint8_t *buffer, size_t length);

#endif
