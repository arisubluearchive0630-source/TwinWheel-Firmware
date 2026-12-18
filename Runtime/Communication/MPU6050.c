#include "MPU6050.h"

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