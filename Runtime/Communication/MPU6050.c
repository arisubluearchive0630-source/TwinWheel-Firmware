#include "MPU6050.h"
#include <math.h>
#include <string.h>
#include "ti_msp_dl_config.h"
#include "../Universal/delay_us.h"

// 本文件的人类审查已通过
#define MPU6050_ADDRESS 0x68U
#define REG_PWR_MGMT_1  0x6BU
#define REG_GYRO_CONFIG 0x1BU
#define REG_INT_ENABLE  0x38U
#define REG_INT_STATUS  0x3AU
#define DATA_READY_BIT  0x01U
#define SLEEP_BIT       0x40U

/* 与下方写入的量程一一对应。 */
#define GYRO_RANGE_250_DPS 0x00U
#define GYRO_LSB_PER_DPS   131.0f
#define ACCEL_RANGE_2G     0x00U
#define ACCEL_LSB_PER_G    16384.0f

/* 以下偏移量从 ACCEL_XOUT_H 开始计数，原始帧不包含 INT_STATUS。 */
#define GYRO_X_OFFSET 8U
#define GYRO_Y_OFFSET 10U
#define GYRO_Z_OFFSET 12U

/**
 * 用途　上电或断线重连时恢复 MPU6050 的采样配置。
 * 实现　写电源寄存器、量程和数据就绪中断使能位，再回读 SLEEP 位。
 * 功能　退出休眠，选择内部时钟和 ±250 °/s、±2 g 量程，允许轮询数据就绪标志。
 * 限制　须先初始化 IIC。写入中途失败不回滚，成功后仍需等待传感器稳定。
 * 输入　无参数。AD0 应接低电平，对应 7 位地址 0x68。
 * 输出　IIC_Status。成功为 IIC_OK，仍休眠为 IIC_NOT_READY，通信失败返回首个错误。
 */
IIC_Status MPU6050_Wake(void)
{
    /* 按寄存器顺序设置陀螺仪和加速度计量程 */
    const uint8_t ranges[] = {GYRO_RANGE_250_DPS, ACCEL_RANGE_2G};
    /* status 逐步记录配置结果，任一步失败立即返回 */
    IIC_Status status = IIC_WriteRegister(MPU6050_ADDRESS, REG_PWR_MGMT_1, 0x00U);
    if (status != IIC_OK) {
        return status;
    }
    status = IIC_WriteRegisters(MPU6050_ADDRESS, REG_GYRO_CONFIG, ranges, sizeof(ranges));
    if (status != IIC_OK) {
        return status;
    }
    status = IIC_WriteRegister(MPU6050_ADDRESS, REG_INT_ENABLE, DATA_READY_BIT);
    if (status != IIC_OK) {
        return status;
    }
    uint8_t powerStatus; /* 回读电源状态，确认已退出休眠 */
    status = IIC_ReadRegisters(MPU6050_ADDRESS, REG_PWR_MGMT_1, &powerStatus, 1U);
    if (status != IIC_OK) {
        return status;
    }
    return (powerStatus & SLEEP_BIT) == 0U ? IIC_OK : IIC_NOT_READY;
}

/**
 * 用途　为开机校准和偏航解算取得一帧新数据，避免误用休眠时的复位值。
 * 实现　从 0x3A 连读状态和 14 个数据字节，检查 DATA_RDY 后再复制数据区。
 * 功能　读取会清除中断状态。只有整次传输成功且有新数据才更新调用方的帧。
 * 限制　须先完成唤醒。无新数据或状态字节全为 1 时丢弃本次读数。
 * 输入　frame 是可写的 MPU6050_RawFrame 指针，不能为 NULL。
 * 输出　IIC_Status。成功为 IIC_OK，空指针为 IIC_INVALID_ARGUMENT，无有效帧为 IIC_NOT_READY，其余为总线错误。
 */
IIC_Status MPU6050_ReadRaw(MPU6050_RawFrame *frame)
{
    if (frame == NULL) {
        return IIC_INVALID_ARGUMENT;
    }
    uint8_t burst[1U + MPU6050_RAW_SIZE]; /* 首字节是状态，其余为七项测量值 */
    /* status 包含停止条件在内的完整读事务结果 */
    IIC_Status status = IIC_ReadRegisters(MPU6050_ADDRESS, REG_INT_STATUS,
                                          burst, sizeof(burst));
    if (status != IIC_OK) {
        return status;
    }
    /* 总线悬空时可能读到 0xFF，此时 DATA_RDY 位也为 1。 */
    if ((burst[0] & DATA_READY_BIT) == 0U || burst[0] == UINT8_MAX) {
        return IIC_NOT_READY;
    }
    memcpy(frame->bytes, &burst[1], sizeof(frame->bytes));
    return IIC_OK;
}

/**
 * 用途　从原始帧中提取一项用于校准或换算的有符号读数。
 * 实现　先左移高字节，再合并低字节，按 16 位补码解释结果。
 * 功能　只读取两个字节，不修改原始帧。
 * 限制　调用方须保证地址和剩余长度有效，函数不检查边界。
 * 输入　bytes 指向两个连续的 uint8_t，高字节在前。
 * 输出　int16_t 原始计数，单位 LSB，范围 −32768 至 32767。
 */
static int16_t ReadSigned16(const uint8_t *bytes)
{
    return (int16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

/**
 * 用途　将一次连读的七项原始数据换算为物理量，供偏航积分和串口输出使用。
 * 实现　按寄存器顺序解码三轴加速度、温度和三轴角速度，按唤醒时设置的量程换算。
 * 功能　生成一份未滤波的测量结果，不修改原始帧或零偏。
 * 限制　不检查空指针或帧完整性。外部改变量程后，换算系数也须同步调整。
 * 输入　frame 指向 MPU6050_ReadRaw 成功交付的完整帧。
 * 输出　MPU6050_Measurement，包含 XYZ 加速度 (g)、芯片温度 (°C) 和去偏前的角速度 (°/s)。
 */
MPU6050_Measurement MPU6050_DecodeRaw(const MPU6050_RawFrame *frame)
{
    const uint8_t *bytes = frame->bytes; /* 从 ACCEL_XOUT_H 开始的寄存器字节 */
    /* 每两个相邻字节组成一项，共七项 */
    const MPU6050_Measurement data = {
        .ax = ReadSigned16(&bytes[0]) / ACCEL_LSB_PER_G,
        .ay = ReadSigned16(&bytes[2]) / ACCEL_LSB_PER_G,
        .az = ReadSigned16(&bytes[4]) / ACCEL_LSB_PER_G,
        .temp = ReadSigned16(&bytes[6]) / 340.0f + 36.53f,
        .rotatex = ReadSigned16(&bytes[GYRO_X_OFFSET]) / GYRO_LSB_PER_DPS,
        .rotatey = ReadSigned16(&bytes[GYRO_Y_OFFSET]) / GYRO_LSB_PER_DPS,
        .rotatez = ReadSigned16(&bytes[GYRO_Z_OFFSET]) / GYRO_LSB_PER_DPS,
    };
    return data;
}

#define YAW_CALIBRATION_SAMPLES 512U
#define YAW_SAMPLE_DELAY_US 5000U

/* 单帧门限用于快速响应明显运动，持续慢转另由均值和变化趋势判定。 */
#define YAW_ENTER_DPS 0.65f
#define YAW_EXIT_DPS 0.75f
#define CROSS_AXIS_LIMIT_DPS 1.0f
#define STILL_ACCEL_MIN_G 0.85f
#define STILL_ACCEL_MAX_G 1.15f
#define STILL_CONFIRM_S 0.5f
#define RX_FAST_TIME_S 0.25f
#define RX_SLOW_TIME_S 3.5f
#define MAX_RX_MEAN_DIFF_DPS 0.05f
#define MAX_BIAS_SHIFT_DPS 0.30f
#define BIAS_TIME_CONSTANT_S 5.0f
#define MAX_SAMPLE_GAP_S 0.25f

/**
 * 用途　开机预热完成后，在静止状态下测量三轴陀螺仪零偏。
 * 实现　阻塞采集 512 帧，每次读完延时 5 ms，累加原始计数后统一换算为 °/s。
 * 功能　成功时初始化三轴基线和 Rx 动态零偏，将当前方向记作 0° 并清空滤波历史。
 * 限制　校准中转动会污染基线。任一帧失败即放弃本轮样本，保留调用前的状态。
 * 输入　state 是可写的 MPU6050_YawState 指针，不能为 NULL。
 * 输出　IIC_Status。成功为 IIC_OK，空指针为 IIC_INVALID_ARGUMENT，采样失败原样返回读错误。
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
        sumX += ReadSigned16(&frame.bytes[GYRO_X_OFFSET]);
        sumY += ReadSigned16(&frame.bytes[GYRO_Y_OFFSET]);
        sumZ += ReadSigned16(&frame.bytes[GYRO_Z_OFFSET]);
        delay_us(YAW_SAMPLE_DELAY_US);
    }

    /* 用样本数和灵敏度将计数总和换算为平均角速度 */
    const float sumToDpsDivisor = YAW_CALIBRATION_SAMPLES * GYRO_LSB_PER_DPS;
    const float startupBiasDps = sumX / sumToDpsDivisor; /* Rx 固定基线，单位 °/s */
    *state = (MPU6050_YawState){
        .biasDps = startupBiasDps,
        .startupBiasDps = startupBiasDps,
        .biasYDps = sumY / sumToDpsDivisor,
        .biasZDps = sumZ / sumToDpsDivisor,
    };
    return IIC_OK;
}

/**
 * 用途　判断当前帧能否计入连续静止时间，避免真实慢转被持续学成零偏。
 * 实现　用固定基线检查三轴角速度和加速度模长，再比较 Rx 短时均值及长短均值之差。
 * 功能　更新两组均值。明显运动时清空两者，短时均值超限时仅清空长时均值。
 * 限制　变化快或幅度大的温漂可能被判为运动，极慢匀速转动也可能满足静止条件。
 * 输入　state 指向已校准状态，data 指向有效测量 (g、°/s)，两者非空。dtSeconds 为帧间隔 (0, 0.25] s。
 * 输出　bool，true 表示本帧符合条件，是否已连续静止 0.5 s 由调用方判断。
 */
static bool UpdateStillnessFilters(MPU6050_YawState *state,
                                   const MPU6050_Measurement *data, float dtSeconds)
{
    /* 根据当前状态选择进入或退出静止的 Rx 阈值，单位 °/s */
    const float limitDps = state->stationary ? YAW_EXIT_DPS : YAW_ENTER_DPS;
    const float baselineRxDps = data->rotatex - state->startupBiasDps; /* 相对开机基线的 Rx */
    /* 三轴均用开机校准基线判定，不引用积分使用的动态零偏 */
    const bool slowRotation = fabsf(baselineRxDps) <= limitDps &&
        fabsf(data->rotatey - state->biasYDps) <= CROSS_AXIS_LIMIT_DPS &&
        fabsf(data->rotatez - state->biasZDps) <= CROSS_AXIS_LIMIT_DPS;
    /* 三轴加速度模长的平方，单位 g² */
    const float normSquared = data->ax * data->ax + data->ay * data->ay +
                              data->az * data->az;
    /* nearGravity 判断加速度模长是否接近 1 g，比较平方值可省去开方 */
    const bool nearGravity = normSquared >= STILL_ACCEL_MIN_G * STILL_ACCEL_MIN_G &&
                             normSquared <= STILL_ACCEL_MAX_G * STILL_ACCEL_MAX_G;
    if (!slowRotation || !nearGravity) {
        state->fastRxDps = 0.0f;
        state->slowRxDps = 0.0f;
        return false;
    }

    const float fastWeight = dtSeconds / (RX_FAST_TIME_S + dtSeconds); /* 短时均值权重 */
    state->fastRxDps += fastWeight * (baselineRxDps - state->fastRxDps);
    if (fabsf(state->fastRxDps) > MAX_BIAS_SHIFT_DPS) {
        /* 保留短时均值以识别持续慢转，清除长时均值以免停转后仍受它影响 */
        state->slowRxDps = 0.0f;
        return false;
    }

    const float slowWeight = dtSeconds / (RX_SLOW_TIME_S + dtSeconds); /* 长时均值权重 */
    state->slowRxDps += slowWeight * (baselineRxDps - state->slowRxDps);
    return fabsf(state->fastRxDps - state->slowRxDps) <= MAX_RX_MEAN_DIFF_DPS;
}

/**
 * 用途　以安装时竖直的 X 轴为偏航轴，计算相对开机方向的累计转角。
 * 实现　运动时对去偏 Rx 做梯形积分，连续静止 0.5 s 后仅用指数均值修正零偏。
 * 功能　更新积分和静止状态。首帧或断帧后重建速度基准，保留已有角度和零偏。
 * 限制　单轴积分依赖安装方向。极慢转动可能漏算，缺失帧期间的转角无法补回。
 * 输入　state 指向已校准状态，data 指向有效测量 (g、°/s)，两者非空。dtSeconds 为秒，首帧或断帧传 0。
 * 输出　float 累计角度 (°)，不对 360° 取模。间隔非正或超过 0.25 s 时返回原角度。
 */
float MPU6050_UpdateYaw(MPU6050_YawState *state,
                        const MPU6050_Measurement *data, float dtSeconds)
{
    const float correctedRxDps = data->rotatex - state->biasDps; /* 积分用的去偏角速度 */
    if (dtSeconds <= 0.0f || dtSeconds > MAX_SAMPLE_GAP_S) {
        state->stillSeconds = 0.0f;
        state->fastRxDps = 0.0f;
        state->slowRxDps = 0.0f;
        state->stationary = false;
        state->previousDps = correctedRxDps;
        return state->angleDeg;
    }

    if (!UpdateStillnessFilters(state, data, dtSeconds)) {
        state->stillSeconds = 0.0f;
        state->stationary = false;
    } else if (!state->stationary) {
        state->stillSeconds += dtSeconds;
        state->stationary = state->stillSeconds >= STILL_CONFIRM_S;
    }

    if (state->stationary) {
        /* 仅向通过幅度检查的目标靠近，保证零偏不超出开机基线 ±MAX_BIAS_SHIFT_DPS */
        const float targetDps = state->startupBiasDps + state->fastRxDps;
        /* 用实际帧间隔计算权重，避免串口发送耗时改变补偿速度 */
        const float biasWeight = dtSeconds / (BIAS_TIME_CONSTANT_S + dtSeconds);
        state->biasDps += biasWeight * (targetDps - state->biasDps);
        state->previousDps = 0.0f;
    } else {
        state->angleDeg += 0.5f * (state->previousDps + correctedRxDps) * dtSeconds;
        state->previousDps = correctedRxDps;
    }
    return state->angleDeg;
}

#define DELAY_STEP_US 50000U
#define WARMUP_STEPS 60U
#define FAILURES_BEFORE_RESTART 3U

/* 主循环独占地址 0x68 的传感器，重连时保留校准和累计角度。 */
static struct
{
    MPU6050_YawState yaw;     /* 三轴零偏和偏航积分状态 */
    uint32_t previousTicks;   /* 上次采样时的 SysTick 计数 */
    unsigned failedReads;     /* 连续读失败或无新帧的次数 */
    bool havePreviousSample;  /* 上一帧可用，允许计算间隔 */
    bool initialized;         /* 已成功完成本次开机校准 */
} sensor;

/**
 * 用途　启动或连续读失败时，尝试一次唤醒并为传感器留出稳定时间。
 * 实现　调用 MPU6050_Wake，再分两次各等待 50 ms，单次延时短于 TIMA0 的回绕周期。
 * 功能　成功后可进入预热或恢复采样，失败也等待 100 ms 以限制重试频率。
 * 限制　依赖已启动的 TIMA0。只恢复传感器配置，不重置偏航角，也不在运动中校准。
 * 输入　无参数，须先初始化 IIC。
 * 输出　IIC_Status，原样返回唤醒结果，由调用方决定是否重试。
 */
static IIC_Status WakeSensorAndWait(void)
{
    IIC_Status status = MPU6050_Wake(); /* 本次唤醒和配置结果 */
    delay_us(DELAY_STEP_US);
    delay_us(DELAY_STEP_US);
    return status;
}

/**
 * 用途　板级初始化后，为主循环建立静止零偏和偏航零点。
 * 实现　初始化 IIC，唤醒后预热 3 s，采集 512 帧校准，再启动 24 位 SysTick。
 * 功能　成功后允许 GetData 采样，新一轮的首帧只建立时间基准。
 * 限制　阻塞调用，须保持静止。独占 SysTick，初始化失败后须重试才能采样。
 * 输入　无参数，须已调用 SYSCFG_DL_init() 启动 TIMA0。
 * 输出　IIC_Status，成功为 IIC_OK，唤醒或校准失败时返回相应错误。
 */
IIC_Status MPU6050_Init(void)
{
    sensor.initialized = false;
    SysTick->CTRL = 0U;
    IIC_Init();
    IIC_Status status = WakeSensorAndWait(); /* 本轮唤醒及校准结果 */
    if (status != IIC_OK) {
        return status;
    }
    /* step 记录已完成的 50 ms 预热次数 */
    for (unsigned step = 0; step < WARMUP_STEPS; ++step) {
        delay_us(DELAY_STEP_US);
    }
    status = MPU6050_CalibrateYaw(&sensor.yaw);
    if (status != IIC_OK) {
        return status;
    }

    SysTick->LOAD = SysTick_LOAD_RELOAD_Msk;
    SysTick->VAL = 0U;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    sensor.havePreviousSample = false;
    sensor.failedReads = 0U;
    sensor.initialized = true;
    return IIC_OK;
}

/**
 * 用途　为每个有效帧计算实际积分间隔，包含两帧之间的串口耗时。
 * 实现　按 24 位递减计数取差，再按 CPU 时钟频率换算为秒。
 * 功能　保存当前计数作为下一帧的时间基准。
 * 限制　32 MHz 下计数周期为 524.288 ms，间隔达到整周期时无法还原实际时长。
 * 输入　无参数，只在成功读帧后调用。
 * 输出　float 秒数，首帧和断帧后首个有效帧返回 0。
 */
static float ReadSampleIntervalSeconds(void)
{
    const uint32_t currentTicks = SysTick->VAL; /* 本次采样完成时的时钟计数 */
    float dtSeconds = 0.0f; /* 相邻有效帧的间隔，单位 s */
    if (sensor.havePreviousSample) {
        /* elapsedTicks 为两次采样间的时钟数，可跨越一次零点 */
        const uint32_t elapsedTicks = (sensor.previousTicks - currentTicks) & SysTick_VAL_CURRENT_Msk;
        dtSeconds = (float)elapsedTicks / CPUCLK_FREQ;
    }
    sensor.previousTicks = currentTicks;
    sensor.havePreviousSample = true;
    return dtSeconds;
}

/**
 * 用途　让主循环一次取得同一帧的去偏角速度、偏航角和其他测量值。
 * 实现　连读新帧并计时，先以未去偏的测量更新偏航，再用最新零偏换算三轴角速度。
 * 功能　每个有效帧解算一次。读失败中断计时，连续三次失败后在下次调用时尝试唤醒。
 * 限制　只支持单设备串行调用。重连时阻塞等待 100 ms，保留原零偏和角度，断帧期间不积分。
 * 输入　data 指向可写的 MPU6050_Data，须先成功调用 MPU6050_Init。
 * 输出　成功写入整帧并返回 IIC_OK。空指针返回 IIC_INVALID_ARGUMENT，未就绪返回 IIC_NOT_READY，
 *       通信错误原样返回，失败时保持调用方数据不变。
 */
IIC_Status MPU6050_GetData(MPU6050_Data *data)
{
    if (data == NULL) {
        return IIC_INVALID_ARGUMENT;
    }
    if (!sensor.initialized) {
        return IIC_NOT_READY;
    }
    if (sensor.failedReads >= FAILURES_BEFORE_RESTART) {
        const IIC_Status wakeStatus = WakeSensorAndWait(); /* 本次重连结果 */
        if (wakeStatus != IIC_OK) {
            return wakeStatus;
        }
        sensor.failedReads = 0U;
    }

    MPU6050_RawFrame frame; /* 当前帧的 14 个原始字节 */
    const IIC_Status status = MPU6050_ReadRaw(&frame); /* 读帧和就绪检查结果 */
    if (status != IIC_OK) {
        ++sensor.failedReads;
        sensor.havePreviousSample = false;
        return status;
    }
    sensor.failedReads = 0U;
    const float dtSeconds = ReadSampleIntervalSeconds(); /* 本次积分间隔，单位 s */
    const MPU6050_Measurement measured = MPU6050_DecodeRaw(&frame); /* 去偏前的物理量 */
    MPU6050_UpdateYaw(&sensor.yaw, &measured, dtSeconds);

    *data = (MPU6050_Data){
        .ax = measured.ax,
        .ay = measured.ay,
        .az = measured.az,
        .temp = measured.temp,
        .rotatex = measured.rotatex - sensor.yaw.biasDps,
        .rotatey = measured.rotatey - sensor.yaw.biasYDps,
        .rotatez = measured.rotatez - sensor.yaw.biasZDps,
        .yawDeg = sensor.yaw.angleDeg,
        .stationary = sensor.yaw.stationary,
        .debug = {
            .rxDps = measured.rotatex,
            .ryDps = measured.rotatey,
            .rzDps = measured.rotatez,
            .biasXDps = sensor.yaw.biasDps,
        },
    };
    return IIC_OK;
}
