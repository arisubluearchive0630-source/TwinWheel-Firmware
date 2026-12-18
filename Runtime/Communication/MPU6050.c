#include "MPU6050.h"
#include <math.h>
#include "../Universal/delay_us.h"

#define MPU6050_ADDRESS 0x68U
#define REG_PWR_MGMT_1  0x6BU
#define REG_GYRO_CONFIG 0x1BU
#define REG_ACCEL_XOUT_H 0x3BU

/* 与下方写入的量程一一对应。 */
#define GYRO_RANGE_250_DPS 0x00U
#define GYRO_LSB_PER_DPS   131.0f
#define ACCEL_RANGE_2G     0x00U
#define ACCEL_LSB_PER_G    16384.0f

/**
 * @brief 上电后唤醒 MPU6050，无参数。
 * @details 将电源管理寄存器 1 写零，使用内部时钟并开启温度测量。
 *          连写 0x1B、0x1C，设置 ±250 °/s、±2 g 并关闭自检。须另等数据稳定。
 * @return IIC_OK 表示写入成功，否则返回总线错误码。
 */
IIC_Status MPU6050_Wake(void)
{
    /* 按寄存器顺序设置陀螺仪和加速度计量程 */
    const uint8_t ranges[] = {GYRO_RANGE_250_DPS, ACCEL_RANGE_2G};
    /* 唤醒失败时跳过量程配置 */
    IIC_Status status = IIC_WriteRegister(MPU6050_ADDRESS, REG_PWR_MGMT_1, 0x00U);
    if (status != IIC_OK) {
        return status;
    }
    return IIC_WriteRegisters(MPU6050_ADDRESS, REG_GYRO_CONFIG, ranges, sizeof(ranges));
}

/**
 * @brief 一次连读 0x3B 至 0x48，保留字节顺序和全部原始位。
 * @details 不检查数据就绪标志，连续调用可能读到同一帧。
 * @param[out] frame 非空帧指针，仅在完整传输成功后更新。
 * @return 成功返回 IIC_OK，空指针返回 IIC_INVALID_ARGUMENT，其余为通信错误。
 */
IIC_Status MPU6050_ReadRaw(MPU6050_RawFrame *frame)
{
    if (frame == NULL) {
        return IIC_INVALID_ARGUMENT;
    }
    MPU6050_RawFrame pending; /* 暂存本次读取，避免交付残帧 */
    /* 包括停止条件在内的完整读事务结果 */
    IIC_Status status = IIC_ReadRegisters(MPU6050_ADDRESS, REG_ACCEL_XOUT_H,
                                          pending.bytes, sizeof(pending.bytes));
    if (status == IIC_OK) {
        *frame = pending;
    }
    return status;
}

/**
 * @brief 按高字节在前的顺序组合一个有符号读数，不依赖主机字节序。
 * @param[in] bytes 指向连续两个有效字节，不检查边界。
 * @return 16 位补码对应的原始读数，单位 LSB，不修改输入。
 */
static int16_t ReadSigned16(const uint8_t *bytes)
{
    return (int16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

/**
 * @brief 将同一帧的七个补码读数按量程和温度公式换算，不滤波、不修改原帧。
 * @param[in] frame 非空，指向 MPU6050_ReadRaw 成功返回的完整帧。
 * @return XYZ 加速度 (g)、芯片温度 (°C)、XYZ 角速度 (°/s)。
 * @note 若外部修改了 MPU6050_Wake 设置的量程，换算系数也须同步调整。
 */
MPU6050_Data MPU6050_DecodeRaw(const MPU6050_RawFrame *frame)
{
    const uint8_t *bytes = frame->bytes; /* 从 ACCEL_XOUT_H 开始的寄存器字节 */
    /* 每两个相邻字节组成一项，共七项 */
    const MPU6050_Data data = {
        .ax = ReadSigned16(&bytes[0]) / ACCEL_LSB_PER_G,
        .ay = ReadSigned16(&bytes[2]) / ACCEL_LSB_PER_G,
        .az = ReadSigned16(&bytes[4]) / ACCEL_LSB_PER_G,
        .temp = ReadSigned16(&bytes[6]) / 340.0f + 36.53f,
        .rotatex = ReadSigned16(&bytes[8]) / GYRO_LSB_PER_DPS,
        .rotatey = ReadSigned16(&bytes[10]) / GYRO_LSB_PER_DPS,
        .rotatez = ReadSigned16(&bytes[12]) / GYRO_LSB_PER_DPS,
    };
    return data;
}

#define YAW_CALIBRATION_SAMPLES 512U
#define YAW_SAMPLE_DELAY_US 5000U

/* 初始实验参数。退出阈值稍宽，避免静止时被单个小波动反复打断。 */
#define YAW_ENTER_DPS 0.35f
#define YAW_EXIT_DPS 0.50f
#define CROSS_AXIS_LIMIT_DPS 1.0f
#define STILL_ACCEL_MIN_G 0.85f
#define STILL_ACCEL_MAX_G 1.15f
#define STILL_CONFIRM_S 0.5f
#define BIAS_TIME_CONSTANT_S 5.0f
#define MAX_SAMPLE_GAP_S 0.25f

/**
 * @brief 开机静止采样三轴角速度基线，并将当前方向记为 0°。
 * @details 阻塞读取 512 帧，累加原始计数后统一换算为 °/s。
 *          须先唤醒并预热，采样期间的转动会被计入零偏。
 * @param[out] state 非空状态指针，仅在所有样本读取成功后更新。
 * @return 成功返回 IIC_OK，空指针返回 IIC_INVALID_ARGUMENT，读失败返回总线错误。
 */
IIC_Status MPU6050_CalibrateYaw(MPU6050_YawState *state)
{
    if (state == NULL) {
        return IIC_INVALID_ARGUMENT;
    }

    int32_t sumX = 0; /* Rx 原始读数之和，单位 LSB */
    int32_t sumY = 0; /* Ry 原始读数之和，单位 LSB */
    int32_t sumZ = 0; /* Rz 原始读数之和，单位 LSB */
    /* sample 记录已完成的静止采样次数 */
    for (unsigned sample = 0; sample < YAW_CALIBRATION_SAMPLES; ++sample) {
        MPU6050_RawFrame frame; /* 本次静止采样的原始数据 */
        IIC_Status status = MPU6050_ReadRaw(&frame); /* 本次通信结果 */
        if (status != IIC_OK) {
            return status;
        }
        sumX += ReadSigned16(&frame.bytes[8]);
        sumY += ReadSigned16(&frame.bytes[10]);
        sumZ += ReadSigned16(&frame.bytes[12]);
        delay_us(YAW_SAMPLE_DELAY_US);
    }

    /* 将各轴计数之和直接换算为平均角速度 */
    const float divisor = YAW_CALIBRATION_SAMPLES * GYRO_LSB_PER_DPS;
    *state = (MPU6050_YawState){
        .biasDps = sumX / divisor,
        .biasYDps = sumY / divisor,
        .biasZDps = sumZ / divisor,
    };
    return IIC_OK;
}

/**
 * @brief 检查本帧是否符合静止条件，不修改状态。
 * @details 比较三轴去偏角速度和加速度模长的平方，省去开方。
 *          匀速慢转也可能满足条件，须由调用方继续检查持续时间。
 * @param state 已校准的非空状态指针。
 * @param data 非空解码帧，加速度单位 g，角速度单位 °/s。
 * @return 所有指标都在阈值内时返回 true。
 */
static bool IsStillSample(const MPU6050_YawState *state, const MPU6050_Data *data)
{
    /* 根据当前状态选择进入或退出静止的 Rx 阈值，单位 °/s */
    const float limitDps = state->stationary ? YAW_EXIT_DPS : YAW_ENTER_DPS;
    if (fabsf(data->rotatex - state->biasDps) > limitDps ||
        fabsf(data->rotatey - state->biasYDps) > CROSS_AXIS_LIMIT_DPS ||
        fabsf(data->rotatez - state->biasZDps) > CROSS_AXIS_LIMIT_DPS) {
        return false;
    }

    /* 三轴加速度模长的平方，单位 g² */
    const float normSquared = data->ax * data->ax + data->ay * data->ay +
                              data->az * data->az;
    return normSquared >= STILL_ACCEL_MIN_G * STILL_ACCEL_MIN_G &&
           normSquared <= STILL_ACCEL_MAX_G * STILL_ACCEL_MAX_G;
}

/**
 * @brief 静止时保持当前偏航角并跟踪 Rx 零偏，运动时用梯形法积分。
 * @details 连续静止 0.5 s 后按实际时间间隔更新指数均值。假定 X 轴竖直，
 *          阈值以内的持续慢转可能被误判为静止。
 * @param[in,out] state 非空，指向已完成开机校准的状态。
 * @param[in] data 非空，当前完整解码帧，角速度单位 °/s，加速度单位 g。
 * @param dtSeconds 帧间隔 (s)，首帧或断帧传 0。超过 0.25 s 时重新计时。
 * @return 累计偏航角 (°)，不对 360° 取模，断帧时保留已有角度和零偏。
 */
float MPU6050_UpdateYaw(MPU6050_YawState *state,
                        const MPU6050_Data *data, float dtSeconds)
{
    const float rxDps = data->rotatex - state->biasDps; /* 校正后的 Rx，单位 °/s */
    if (dtSeconds <= 0.0f || dtSeconds > MAX_SAMPLE_GAP_S) {
        state->stillSeconds = 0.0f;
        state->stationary = false;
        state->previousDps = rxDps;
        return state->angleDeg;
    }

    if (!IsStillSample(state, data)) {
        state->stillSeconds = 0.0f;
        state->stationary = false;
    } else if (!state->stationary) {
        state->stillSeconds += dtSeconds;
        state->stationary = state->stillSeconds >= STILL_CONFIRM_S;
    }

    if (state->stationary) {
        /* 用实际帧间隔计算权重，避免串口发送耗时改变补偿速度 */
        const float alpha = dtSeconds / (BIAS_TIME_CONSTANT_S + dtSeconds);
        state->biasDps += alpha * rxDps;
        state->previousDps = 0.0f;
    } else {
        state->angleDeg += 0.5f * (state->previousDps + rxDps) * dtSeconds;
        state->previousDps = rxDps;
    }
    return state->angleDeg;
}
