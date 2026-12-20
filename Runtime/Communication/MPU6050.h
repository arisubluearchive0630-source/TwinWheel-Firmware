#ifndef MPU6050_H
#define MPU6050_H

#include <stdbool.h>
#include "../Universal/IIC.h"

/* 一次成功采样的结果。角速度已去偏，静止时仍保留测量噪声。 */
typedef struct
{
    float ax, ay, az;                /* XYZ 加速度 (g)，含重力 */
    float temp;                      /* 芯片温度 (°C) */
    float rotatex, rotatey, rotatez; /* XYZ 角速度 (°/s)，X 扣动态零偏，Y/Z 扣开机零偏 */
    float yawDeg;                    /* 绕竖直 X 轴的累计偏航角 (°)，校准后从零开始 */
    bool stationary;                 /* 已确认静止，暂停偏航积分 */
    struct
    {
        float rxDps, ryDps, rzDps; /* 同一帧去偏前的角速度 (°/s)，供串口对照 */
        float biasXDps;             /* 本帧更新后的 X 轴零偏 (°/s) */
    } debug;
} MPU6050_Data;

/* SYSCFG_DL_init() 后静止调用。初始化 IIC，预热并校准，独占 SysTick。
 * 失败可重试。每次成功初始化都会重新确定零偏和偏航零点。 */
IIC_Status MPU6050_Init(void);

/* 主循环每次调用采集并解算一帧，只有 IIC_OK 才写入 data。
 * 未初始化或无新帧返回 IIC_NOT_READY。连续失败三次后，下次调用尝试重连。
 * 单设备阻塞接口，重连等待 100 ms。正常采样间隔应不超过 250 ms。 */
IIC_Status MPU6050_GetData(MPU6050_Data *data);

/* 以下为独立采集和解算接口。自行管理时序时使用，勿与 GetData 交替读帧。 */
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
    float rotatex, rotatey, rotatez; // 去偏前的 XYZ 角速度，单位 °/s
} MPU6050_Measurement;

/* AD0 接低电平。先调用 IIC_Init()，唤醒后等待传感器稳定再读取。 */
IIC_Status MPU6050_Wake(void);
/* 轮询并清除数据就绪标志。无新帧返回 IIC_NOT_READY，失败不修改 frame。 */
IIC_Status MPU6050_ReadRaw(MPU6050_RawFrame *frame);

/* 输入成功读取的完整帧，返回加速度 (g)、芯片温度 (°C) 和角速度 (°/s)。 */
MPU6050_Measurement MPU6050_DecodeRaw(const MPU6050_RawFrame *frame);

/* 每次上电清零。假定安装后传感器 X 轴竖直，正方向遵循右手定则。 */
typedef struct
{
    float biasDps;        /* 当前积分用的 Rx 动态零偏，单位 °/s */
    float startupBiasDps; /* Rx 开机基线，静止判定不跟随动态零偏，单位 °/s */
    float biasYDps;       /* Ry 开机基线，单位 °/s */
    float biasZDps;       /* Rz 开机基线，单位 °/s */
    float fastRxDps;      /* 相对开机基线的 Rx 短时均值，单位 °/s */
    float slowRxDps;      /* 相对开机基线的 Rx 长时均值，单位 °/s */
    float previousDps;    /* 上次积分速度，静止时为零，单位 °/s */
    float stillSeconds;   /* 连续满足静止条件的时长，单位 s */
    bool stationary;      /* 是否已确认静止并允许更新 Rx 零偏 */
    float angleDeg;       /* 相对开机方向的累计偏航角，单位 ° */
} MPU6050_YawState;

/* 对静止样本求均值，成功后重置偏航角。采样失败时保留原状态。 */
IIC_Status MPU6050_CalibrateYaw(MPU6050_YawState *state);

/* 输入尚未去偏的解码帧和采样间隔 (s)，首帧或断帧后传 0。返回累计偏航角 (°)。
 * 静止时只在开机基线附近更新 Rx 零偏，极慢匀速转动仍可能与温漂混淆。 */
float MPU6050_UpdateYaw(MPU6050_YawState *state,
                        const MPU6050_Measurement *data, float dtSeconds);

#endif
