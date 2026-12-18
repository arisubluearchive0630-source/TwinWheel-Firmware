#ifndef MPU6050_H
#define MPU6050_H

#include <stdbool.h>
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

/* 每次上电清零。假定安装后传感器 X 轴竖直，正方向遵循右手定则。 */
typedef struct
{
    float biasDps;       /* 静止时 Rx 的平均零偏，单位 °/s */
    float biasYDps;      /* 静止检测用的 Ry 开机基线，单位 °/s */
    float biasZDps;      /* 静止检测用的 Rz 开机基线，单位 °/s */
    float previousDps;   /* 上次积分速度，静止时为零，单位 °/s */
    float stillSeconds;  /* 连续满足静止条件的时长，单位 s */
    bool stationary;     /* 是否已确认静止并允许更新 Rx 零偏 */
    float angleDeg;      /* 相对开机方向的累计偏航角，单位 ° */
} MPU6050_YawState;

/* 对静止样本求均值，成功后重置偏航角。采样失败时保留原状态。 */
IIC_Status MPU6050_CalibrateYaw(MPU6050_YawState *state);

/* 输入完整解码帧和采样间隔 (s)，静止时更新 Rx 零偏，返回累计偏航角 (°)。 */
float MPU6050_UpdateYaw(MPU6050_YawState *state,
                        const MPU6050_Data *data, float dtSeconds);

#endif
