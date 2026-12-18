#ifndef MPU6050_H
#define MPU6050_H

#include "../Universal/IIC.h"

#define MPU6050_RAW_SIZE 14U

/* 按寄存器顺序保存加速度 XYZ、温度、陀螺仪 XYZ，每项高字节在前。 */
typedef struct
{
    uint8_t bytes[MPU6050_RAW_SIZE];
} MPU6050_RawFrame;

typedef struct
{
    float ax, ay, az;                // XYZ 加速度，单位 g
    float temp;                      // 芯片温度，单位 °C
    float rotatex, rotatey, rotatez; // XYZ 角速度，单位 °/s
} MPU6050_Data;

/* AD0 接低电平。先调用 IIC_Init()，唤醒后等待传感器稳定再读取。 */
IIC_Status MPU6050_Wake(void);
IIC_Status MPU6050_ReadRaw(MPU6050_RawFrame *frame);

/* 输入成功读取的完整帧，返回加速度 (g)、芯片温度 (°C) 和角速度 (°/s)。 */
MPU6050_Data MPU6050_DecodeRaw(const MPU6050_RawFrame *frame);

#endif
