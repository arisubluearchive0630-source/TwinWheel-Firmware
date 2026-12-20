#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ti_msp_dl_config.h"
#include "Runtime/Communication/MPU6050.h"
#include "Runtime/Universal/delay_us.h"

int RunFirmware(void); /* 主机测试将 src/main.c 的入口改名，保留实际主循环 */
TestSysTick testTicks; /* 由模拟延时推进的 24 位计数器 */

#define SAMPLE_INTERVAL_US 5000U
#define REST_SAMPLES 12000U
#define LAST_RECOVERY_READ 57U
#define LAST_TEST_READ (LAST_RECOVERY_READ + REST_SAMPLES)

static unsigned wakeAttempts; /* 包括失败在内的唤醒次数 */
static unsigned sinceWakeUs; /* 最近一次唤醒后的微秒数 */
static unsigned calibrationReads; /* 包含中断前样本的校准读数 */
static unsigned runtimeReads; /* 运行时读取序号，含失败帧 */
static int16_t rxDriftLsb; /* 静止测试注入的 X 轴温漂计数 */
static bool sleeping; /* 传感器是否处于休眠状态 */
static bool rangesSet; /* 是否已写入两个量程寄存器 */
static bool dataReadyEnabled; /* 是否已使能数据就绪标志 */

/**
 * 用途　为主循环提供可重复的等待和采样间隔。
 * 实现　按 CPUCLK_FREQ 将微秒换算为时钟数，按 24 位递减计数。
 * 功能　同时更新唤醒后等待时长和模拟 SysTick。
 * 限制　不模拟实际执行时间、晶振误差或中断。
 * 输入　us 为 uint16_t 微秒数，0 表示时间不前进。
 * 输出　无返回值。
 */
void delay_us(uint16_t us)
{
    sinceWakeUs += us;
    const uint32_t elapsedTicks = us * (CPUCLK_FREQ / 1000000U); /* 延时对应的时钟数 */
    testTicks.VAL = (testTicks.VAL - elapsedTicks) & SysTick_VAL_CURRENT_Msk;
}

/**
 * 用途　模拟传感器单独掉电重启。
 * 实现　将休眠位置位，并清除量程和数据就绪配置。
 * 功能　主控状态保持不变，传感器在下一次唤醒前只返回零帧。
 * 限制　不模拟电源上升过程，掉线时的 NACK 由测试场景单独注入。
 * 输入　无参数。
 * 输出　无返回值。
 */
static void PowerCycle(void)
{
    sleeping = true;
    rangesSet = false;
    dataReadyEnabled = false;
}

/**
 * 用途　为固件入口建立传感器的初始状态。
 * 实现　调用 PowerCycle 复位模拟寄存器。
 * 功能　传感器进入休眠，等待主控唤醒。
 * 限制　仅模拟传感器状态，引脚行为由 test_bus.c 验证。
 * 输入　无参数。
 * 输出　无返回值。
 */
void IIC_Init(void)
{
    PowerCycle();
}

/**
 * 用途　验证电源配置和重连失败后的等待、重试行为。
 * 实现　按电源寄存器写入次数注入第三次无应答和第四次仍休眠两种故障。
 * 功能　更新唤醒次数、休眠状态、计时和数据就绪使能位。
 * 限制　仅支持本测试的两种单字节写入，参数、间隔或唤醒次数异常触发断言。
 * 输入　address 为 0x68，reg 和 value 分别为电源配置 0x6B、0 或中断配置 0x38、1。
 * 输出　IIC_Status，第三次唤醒返回 IIC_NACK，其余返回 IIC_OK，真实休眠状态由回读确认。
 */
IIC_Status IIC_WriteRegister(uint8_t address, uint8_t reg, uint8_t value)
{
    assert(address == 0x68U);
    if (reg == 0x6BU) {
        assert(value == 0U && wakeAttempts < 6U);
        assert(wakeAttempts == 0U || sinceWakeUs >= 100000U);
        sinceWakeUs = 0U;
        ++wakeAttempts;
        if (wakeAttempts == 3U) {
            return IIC_NACK;
        }
        sleeping = wakeAttempts == 4U;
    } else {
        assert(reg == 0x38U && value == 1U);
        dataReadyEnabled = true;
    }
    return IIC_OK;
}

/**
 * 用途　核对上电与重连后写入的陀螺仪和加速度计量程。
 * 实现　检查地址、起始寄存器、字节数和两个配置值。
 * 功能　成功后标记量程已配置。
 * 限制　只覆盖配置 ±250 °/s 和 ±2 g 的连续写入，参数异常触发断言。
 * 输入　address 为 0x68，reg 为 0x1B，buffer 指向两个零字节，length 为 2。
 * 输出　校验通过返回 IIC_OK。
 */
IIC_Status IIC_WriteRegisters(uint8_t address, uint8_t reg,
                              const uint8_t *buffer, size_t length)
{
    assert(address == 0x68U && reg == 0x1BU && length == 2U);
    assert(buffer[0] == 0U && buffer[1] == 0U);
    rangesSet = true;
    return IIC_OK;
}

/**
 * 用途　复现跨组积分、传感器重启和单次丢帧。
 * 实现　每帧推进 5 ms，第二帧跨越 SysTick 零点，按读取序号注入运动和通信异常。
 * 功能　更新模拟时钟、读取序号和设备状态，将转速叠加到带零偏的 Rx 上。
 * 限制　只接受完成校准后的调用，校准样本数错误或超过测试帧数触发断言。
 * 输入　rxDps 是可写 int 指针，调用方传入静止零偏，单位 °/s。
 * 输出　IIC_Status，模拟丢应答返回 IIC_NACK，其余返回 IIC_OK。
 */
static IIC_Status SimulateRuntimeSample(int *rxDps)
{
    assert(calibrationReads == 8U + 512U);
    ++runtimeReads;
    assert(runtimeReads <= LAST_TEST_READ);
    if (runtimeReads == 1U) {
        /* 第一帧还剩 2.5 ms，第二帧跨过零点。错误的计数方向会少积 0.45°。 */
        testTicks.VAL = (CPUCLK_FREQ / 1000U) * 15U / 2U;
    }
    delay_us(SAMPLE_INTERVAL_US);

    /* 两次掉电分别模拟先丢应答再返回零帧，以及从一开始就应答零帧。 */
    if (runtimeReads == 21U || runtimeReads == 55U) {
        PowerCycle();
    }
    if (runtimeReads == 21U || runtimeReads == 22U || runtimeReads == 34U) {
        return IIC_NACK;
    }
    if (runtimeReads <= 20U) {
        *rxDps += 90;
    } else if (runtimeReads >= 35U && runtimeReads <= 54U) {
        *rxDps -= 90;
    }
    return IIC_OK;
}

/**
 * 用途　模拟传感器的电源回读、校准中断和包含状态的连续读。
 * 实现　第八次校准读取时断电。运行首帧加入 Y/Z 转动，按用例叠加 X 轴温漂后组帧。
 * 功能　更新校准或运行计数，填充电源状态或测量数据。休眠时应答全零。
 * 限制　只模拟驱动访问的寄存器，地址、长度或稳定等待时长不符合预期时断言失败。
 * 输入　address 为 0x68。reg 为 0x6B 或 0x3A，buffer 分别可写 1 或 15 字节，length 与之相符。
 * 输出　IIC_Status，模拟丢应答返回 IIC_NACK，其他情况返回 IIC_OK。
 */
IIC_Status IIC_ReadRegisters(uint8_t address, uint8_t reg, uint8_t *buffer, size_t length)
{
    assert(address == 0x68U);
    if (reg == 0x6BU) {
        assert(length == 1U);
        buffer[0] = sleeping ? 0x40U : 0U;
        return IIC_OK;
    }
    assert(reg == 0x3AU && length == 15U && sinceWakeUs >= 100000U);
    memset(buffer, 0, length);
    int rxDps = 1; /* 静止原始读数，单位 °/s */
    if (testTicks.CTRL == 0U) {
        assert(sinceWakeUs >= 3100000U);
        ++calibrationReads;
        if (calibrationReads == 8U) {
            PowerCycle();
        } else if (calibrationReads < 8U) {
            rxDps = 20; /* 中断前的样本不得混入下次校准 */
        }
    } else {
        const IIC_Status status = SimulateRuntimeSample(&rxDps); /* 当前帧应答结果 */
        if (status != IIC_OK) {
            return status;
        }
    }
    if (sleeping) {
        return IIC_OK; /* 总线有应答，但状态字和数据都为零 */
    }

    assert(rangesSet && dataReadyEnabled);
    const uint16_t rawRx = (uint16_t)(rxDps * 131 + rxDriftLsb); /* 含温漂的 Rx 补码 */
    /* 每列使用不同的值，可检测起始寄存器错一位、大小端颠倒和通道顺序错误。 */
    const uint8_t frame[] = {
        0x01U,                      /* DATA_RDY */
        0x40U, 0x00U,               /* Ax = 1 g */
        0xE0U, 0x00U,               /* Ay = -0.5 g */
        0x10U, 0x00U,               /* Az = 0.25 g */
        0x01U, 0x54U,               /* 340 LSB 对应 37.53 °C */
        (uint8_t)(rawRx >> 8), (uint8_t)rawRx,
        0x01U, 0x06U,               /* Ry = 2 °/s */
        0xFEU, 0x77U,               /* Rz = -3 °/s */
    };
    assert(length == sizeof(frame));
    memcpy(buffer, frame, sizeof(frame));
    if (runtimeReads == 1U) {
        buffer[11] = 0x01U; /* Ry = 3 °/s，扣除 2 后应为 1 */
        buffer[12] = 0x89U;
        buffer[13] = 0xFDU; /* Rz = −5 °/s，扣除 −3 后应为 −2 */
        buffer[14] = 0x71U;
    }
    return IIC_OK;
}

typedef struct {
    unsigned readNumber; /* 输出这行时的累计读次数 */
    unsigned wakes;      /* 此时应完成的唤醒尝试次数 */
    float rateDps;       /* 去偏角速度，单位 °/s */
    float angleDeg;      /* 累计偏航角，单位 ° */
} ExpectedReport;

/**
 * 用途　核对十列串口协议、上报频率以及跨组和断帧时的角度。
 * 实现　按行号查找预期状态，匹配固定通道，解析变化的四列，检查行尾和角度误差。
 * 功能　只读当前行和模拟器计数，不推进时间。
 * 限制　只适用于本测试的运动序列和输出精度，字段错位或数值超差触发断言。
 * 输入　line 是以 CRLF 结尾的非空 C 字符串，reportNumber 是从 1 开始的行号。
 * 输出　无返回值。
 */
static void CheckReport(const char *line, unsigned reportNumber)
{
    /* 90 °/s × 5 ms = 0.45°。首组积九个间隔，下一组须连同跨组间隔积十个。 */
    static const ExpectedReport turns[] = {
        {10U, 2U,  90.0f, 4.05f},
        {20U, 2U,  90.0f, 8.55f},
        {33U, 5U,   0.0f, 8.55f}, /* 重连后静止，保留断线前的角度 */
        {44U, 5U, -90.0f, 4.50f}, /* 单次 NACK 后重建计时，不应再唤醒 */
        {54U, 5U, -90.0f, 0.00f},
    };
    /* 第二次重连后每十帧输出一次，静置期间不再唤醒。 */
    const unsigned turnReports = sizeof(turns) / sizeof(turns[0]);
    ExpectedReport expected; /* 当前行的读取进度、唤醒次数及运动状态 */
    if (reportNumber <= turnReports) {
        expected = turns[reportNumber - 1U];
    } else {
        const unsigned restReports = reportNumber - turnReports; /* 已收到的静置行数 */
        expected = (ExpectedReport){LAST_RECOVERY_READ + restReports * 10U, 6U, 0.0f, 0.0f};
    }
    assert(runtimeReads == expected.readNumber);
    assert(wakeAttempts == expected.wakes);

    float rawRxDps; /* 第五列原始角速度 */
    float yawDeg; /* 第八列累计偏航角 */
    float biasDps; /* 第九列实时零偏 */
    float rateDps; /* 第十列去偏角速度 */
    int parsedLength = 0; /* 十列结束时的字节位置 */
    /* sscanf 返回成功解析的数值个数，固定列和 %n 不计入其中。 */
    const int parsedFields = sscanf(line, "1.00,-0.50,0.25,37.5,%f,2.00,-3.00,%f,%f,%f%n",
                                    &rawRxDps, &yawDeg, &biasDps, &rateDps, &parsedLength);
    assert(parsedFields == 4);
    assert(strcmp(line + parsedLength, "\r\n") == 0);
    assert(fabsf(biasDps - 1.0f) < 0.001f);
    assert(fabsf(rawRxDps - biasDps - rateDps) < 0.001f);
    assert(fabsf(rateDps - expected.rateDps) < 0.001f);
    assert(fabsf(yawDeg - expected.angleDeg) < 0.001f);
}

/**
 * 用途　捕获 UART_Printf 实际输出，作为固件主循环的测试终点。
 * 实现　逐字节组行，略过启动文本，按行验证十列数据。
 * 功能　更新接收计数，最后一次恢复并静置满 60 秒后以状态码 0 结束测试进程。
 * 限制　单行含换行最多 127 字节，超长或内容异常触发断言。
 * 输入　byte 是一个 uint8_t 串口字节。
 * 输出　无返回值。
 */
void ReceiveChar(uint8_t byte)
{
    static char line[128]; /* 当前串口行，包含结束符 */
    static size_t length; /* 本行已接收的字节数 */
    static unsigned reports; /* 成功收到的十列数据行数 */
    assert(length < sizeof(line) - 1U);
    line[length++] = (char)byte;
    if (byte != '\n') {
        return;
    }
    line[length] = '\0';
    length = 0U;
    if (testTicks.CTRL == 0U) {
        return;
    }
    ++reports;
    CheckReport(line, reports);
    if (runtimeReads == LAST_TEST_READ) {
        puts("PASS firmware: calibration restart, SysTick wrap, 10-column CSV, reconnect, 60 s rest");
        exit(0);
    }
}

/**
 * 用途　检查缓慢加速是否被当成零偏，停转后能否恢复静止。
 * 实现　先静置 1 秒，按 131 LSB/(°/s) 量化，在 20 秒内匀加速到 ±1.5 °/s，再静置 60 秒。
 * 功能　每 5 ms 更新一次偏航角，打印转角及停转后的角度变化。
 * 限制　采用无噪声、X 轴竖直的输入，零偏越界、角度丢失或持续漂移触发断言。
 * 输入　direction 取 +1.0f 或 −1.0f，表示正转或反转。
 * 输出　无返回值。
 */
static void TestRamp(float direction)
{
    MPU6050_YawState yaw = {0}; /* 独立的零偏和积分状态 */
    MPU6050_Measurement data = {.ax = 1.0f}; /* X 轴竖直，其他两轴不转动 */
    for (unsigned sample = 0; sample < 200U; ++sample) { /* 初始静止采样一秒 */
        MPU6050_UpdateYaw(&yaw, &data, 0.005f);
    }
    assert(yaw.stationary);
    for (unsigned sample = 1; sample <= 4000U; ++sample) { /* 匀加速阶段的采样序号 */
        const float rawRx = roundf(131.0f * 1.5f * sample / 4000.0f); /* 量化到整 LSB */
        data.rotatex = direction * rawRx / 131.0f;
        MPU6050_UpdateYaw(&yaw, &data, 0.005f);
        assert(fabsf(yaw.biasDps) < 0.02f);
    }
    const float angle = yaw.angleDeg; /* 停止前的累计角度，应接近 ±15° */
    assert(!yaw.stationary && fabsf(angle - direction * 15.0f) < 0.3f);
    data.rotatex = 0.0f;
    for (unsigned sample = 0; sample < REST_SAMPLES; ++sample) { /* 停转后采样一分钟 */
        MPU6050_UpdateYaw(&yaw, &data, 0.005f);
    }
    assert(yaw.stationary && fabsf(yaw.biasDps) < 0.001f);
    assert(fabsf(yaw.angleDeg - angle) < 0.05f);
    printf("PASS ramp: turn %.4f deg, change after 60 s %+.4f deg\n", angle, yaw.angleDeg - angle);
}

/**
 * 用途　复现慢转后断帧导致静止判定无法恢复的场景。
 * 实现　设置 −1 °/s 基线，叠加 60 LSB 角速度 10 秒，停转时跳过 0.3 秒间隔，再静置 60 秒。
 * 功能　打印断帧前角度及静置后的变化量。
 * 限制　仅模拟一次超长间隔，误积分、未恢复静止或漂移过大触发断言。
 * 输入　无参数。
 * 输出　无返回值。
 */
static void TestSlowTurnAndGap(void)
{
    MPU6050_YawState yaw = {.startupBiasDps = -1.0f, .biasDps = -1.0f}; /* 模拟负零偏 */
    MPU6050_Measurement data = {.ax = 1.0f, .rotatex = -1.0f}; /* 静止起步 */
    for (unsigned sample = 0; sample < 200U; ++sample) { /* 确认初始静止 */
        MPU6050_UpdateYaw(&yaw, &data, 0.005f);
    }
    assert(yaw.stationary);
    data.rotatex += 60.0f / 131.0f;
    for (unsigned sample = 0; sample < 2000U; ++sample) { /* 慢转阶段采样十秒 */
        MPU6050_UpdateYaw(&yaw, &data, 0.005f);
    }
    const float angle = yaw.angleDeg; /* 断帧前的累计偏航角 */
    assert(fabsf(angle - 600.0f / 131.0f) < 0.05f);
    data.rotatex = -1.0f;
    assert(MPU6050_UpdateYaw(&yaw, &data, 0.3f) == angle);
    for (unsigned sample = 0; sample < REST_SAMPLES; ++sample) { /* 断帧后静止采样 */
        MPU6050_UpdateYaw(&yaw, &data, 0.005f);
    }
    assert(yaw.stationary && fabsf(yaw.angleDeg - angle) < 0.01f);
    printf("PASS slow turn: %.4f deg, gap + 60 s rest %+.4f deg\n", angle, yaw.angleDeg - angle);
}

/**
 * 用途　检查带噪声、采样间隔不均匀时能否跟踪缓慢温漂。
 * 实现　以固定种子生成噪声，模拟零偏从 1.0 °/s 逐渐升至 1.2 °/s，再维持 40 秒。
 * 功能　打印动态零偏和静止状态下的累计角度。
 * 限制　使用合成噪声，固定基线被修改、零偏越界或累计角误差过大触发断言。
 * 输入　无参数。
 * 输出　无返回值。
 */
static void TestBiasTracking(void)
{
    MPU6050_YawState yaw = {.startupBiasDps = 1.0f, .biasDps = 1.0f}; /* 开机零偏 */
    MPU6050_Measurement data = {.ax = 1.0f}; /* 传感器保持竖直静止 */
    uint32_t seed = 12345U; /* 可复现的噪声序列 */
    for (unsigned sample = 0; sample < REST_SAMPLES; ++sample) { /* 含温漂的采样序号 */
        /* 每十帧共 50 ms，末帧延长以模拟阻塞串口输出。 */
        const float dtSeconds = sample % 10U == 9U ? 0.0131f : 0.0041f;
        /* 前 20 秒匀速增加的温漂，单位 °/s */
        const float driftDps = sample < 4000U ? 0.2f * sample / 4000U : 0.2f;
        seed = 1664525U * seed + 1013904223U;
        /* 取高 16 位，均匀映射到 ±0.12 °/s */
        const float noiseDps = (float)(seed >> 16) / 65535.0f * 0.24f - 0.12f;
        data.rotatex = roundf((1.0f + driftDps + noiseDps) * 131.0f) / 131.0f;
        MPU6050_UpdateYaw(&yaw, &data, dtSeconds);
        assert(fabsf(yaw.biasDps - yaw.startupBiasDps) <= 0.30f);
    }
    assert(yaw.stationary && yaw.startupBiasDps == 1.0f);
    assert(fabsf(yaw.biasDps - 1.2f) < 0.01f && fabsf(yaw.angleDeg) < 0.05f);
    printf("PASS noisy rest: bias %.4f dps, yaw %+.4f deg\n", yaw.biasDps, yaw.angleDeg);
}

/**
 * 用途　从应用侧验证初始化、三轴去偏、断帧保护和重连后的第一帧。
 * 实现　先中断校准，再读取带已知零偏的样本。逐次检查掉线和唤醒失败时的返回值。
 * 功能　核对同一帧中的测量、去偏值和角度。注入小幅温漂后复位模拟器供主循环重放。
 * 限制　沿用固定运动序列，温漂用固定增量模拟，不包含器件噪声。
 * 输入　无参数，须在固件主循环前首次调用。
 * 输出　无返回值，结果不符时触发断言。
 */
static void TestGetData(void)
{
    MPU6050_Data data = {.yawDeg = 42.0f}; /* 用非零角度检查失败时的写入 */
    assert(MPU6050_GetData(NULL) == IIC_INVALID_ARGUMENT);
    assert(MPU6050_GetData(&data) == IIC_NOT_READY);
    assert(MPU6050_Init() == IIC_NOT_READY);
    assert(MPU6050_GetData(&data) == IIC_NOT_READY);
    assert(data.yawDeg == 42.0f && runtimeReads == 0U);

    assert(MPU6050_Init() == IIC_OK);
    assert(MPU6050_GetData(NULL) == IIC_INVALID_ARGUMENT);
    assert(MPU6050_GetData(&data) == IIC_OK && runtimeReads == 1U);
    assert(data.ax == 1.0f && data.ay == -0.5f && data.az == 0.25f);
    assert(fabsf(data.temp - 37.53f) < 0.001f);
    assert(data.debug.rxDps == 91.0f && data.debug.biasXDps == 1.0f);
    assert(data.debug.ryDps == 3.0f && data.debug.rzDps == -5.0f);
    assert(data.rotatex == 90.0f && data.rotatey == 1.0f && data.rotatez == -2.0f);
    assert(data.yawDeg == 0.0f && !data.stationary);
    for (unsigned sample = 2U; sample <= 20U; ++sample) { /* 转动阶段的帧号 */
        assert(MPU6050_GetData(&data) == IIC_OK);
    }
    assert(fabsf(data.yawDeg - 8.55f) < 0.001f);

    unsigned char saved[sizeof(data)]; /* 断线前整帧的字节副本 */
    memcpy(saved, &data, sizeof(data));
    /* 前三次读帧失败，随后两次唤醒分别无应答和仍在休眠。 */
    const IIC_Status failures[] = {IIC_NACK, IIC_NACK, IIC_NOT_READY, IIC_NACK, IIC_NOT_READY};
    for (size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) { /* 故障序号 */
        assert(MPU6050_GetData(&data) == failures[i]);
        assert(memcmp(saved, &data, sizeof(data)) == 0);
    }
    assert(MPU6050_GetData(&data) == IIC_OK && runtimeReads == 24U);
    assert(data.rotatex == 0.0f && data.rotatey == 0.0f && data.rotatez == 0.0f);
    assert(fabsf(data.yawDeg - 8.55f) < 0.001f && !data.stationary);

    /* 跳至静置段，叠加 6 LSB（约 0.046 °/s）温漂，验证去偏值使用本帧更新后的零偏。 */
    runtimeReads = LAST_RECOVERY_READ;
    rxDriftLsb = 6;
    for (unsigned sample = 0; sample < 400U; ++sample) { /* 静止两秒的采样序号 */
        assert(MPU6050_GetData(&data) == IIC_OK);
        assert(fabsf(data.rotatex - (data.debug.rxDps - data.debug.biasXDps)) < 0.000001f);
    }
    assert(data.stationary && data.debug.biasXDps > 1.0f);
    assert(data.rotatex > 0.0f && data.rotatex < 6.0f / 131.0f);

    rxDriftLsb = 0;
    testTicks = (TestSysTick){0};
    wakeAttempts = 0U;
    sinceWakeUs = 0U;
    calibrationReads = 0U;
    runtimeReads = 0U;
    puts("PASS GetData: init retry, XYZ correction, unchanged output on error, reconnect, live bias");
}

int main(void)
{
    TestRamp(1.0f);
    TestRamp(-1.0f);
    TestSlowTurnAndGap();
    TestBiasTracking();
    TestGetData();
    RunFirmware();
    return 1; /* 只允许在 ReceiveChar 完成全部验证后正常退出 */
}
