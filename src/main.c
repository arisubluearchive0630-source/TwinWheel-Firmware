#include "ti_msp_dl_config.h"
#include <stdbool.h>
#include "../Runtime/Communication/MPU6050.h"
#include "../Runtime/Universal/delay_us.h"
#include "../Runtime/Universal/uart_printf.h"

#define MPU6050_SAMPLES_PER_REPORT 10U

int main(void)
{
    SYSCFG_DL_init();
    IIC_Init();                       /* 初始化 IIC 总线 */
    IIC_Status status = IIC_BUS_BUSY; // 防止二次调用WAKE函数
    do
    {
        status = MPU6050_Wake();
        UART_Printf("Checking IIC status...\r\n");
        if (status == IIC_OK)
        {
            UART_Printf("IIC check passed\r\n");
        }
        else
        {
            UART_Printf("IIC check failed...\r\n");
        }
        delay_us(50000U);
        delay_us(50000U);
    } while (status != IIC_OK); // 阻塞等待iic就绪

    MPU6050_YawState yaw = {0}; /* 本次上电的零偏及偏航积分状态 */
    UART_Printf("Warming up, keep still...\r\n");
    /* step 计数 60 个 50 ms 延时，共预热 3 s，单次不超过 TIMA0 周期 */
    for (unsigned step = 0; step < 60U; ++step) {
        delay_us(50000U);
    }
    UART_Printf("Calibrating gyro, keep still...\r\n");
    while (MPU6050_CalibrateYaw(&yaw) != IIC_OK) {
        UART_Printf("Calibration failed, retrying...\r\n");
        delay_us(50000U);
    }

    /* 让 SysTick 按 CPU 时钟自由递减，不开中断。32 MHz 下约 524 ms 回绕。 */
    SysTick->LOAD = SysTick_LOAD_RELOAD_Msk;
    SysTick->VAL = 0U;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    uint32_t previousTicks = 0U; /* 上次有效采样的计数值 */
    bool havePrevious = false; /* 首帧和断帧后不跨空档积分 */
    unsigned sampleCount = 0U; /* 本轮连续成功解算的帧数 */

    while (1)
    {
        MPU6050_RawFrame frame; /* 当前帧的 14 个原始字节 */
        status = MPU6050_ReadRaw(&frame);
        if (status != IIC_OK)
        {
            havePrevious = false;
            sampleCount = 0U;
            continue;
        }
        const uint32_t ticks = SysTick->VAL; /* 当前采样完成时刻 */
        float dtSeconds = 0.0f; /* 本次积分间隔，单位 s */
        if (havePrevious) {
            /* 24 位递减计数器，正常采样间隔须小于一个回绕周期 */
            const uint32_t elapsedTicks = (previousTicks - ticks) & SysTick_VAL_CURRENT_Msk;
            dtSeconds = (float)elapsedTicks / CPUCLK_FREQ;
        }
        previousTicks = ticks;
        havePrevious = true;
        /* 同一帧换算得到的七个物理量 */
        const MPU6050_Data data = MPU6050_DecodeRaw(&frame);
        /* 保留前七列原始解码值，第八列为相对偏航角，单位 ° */
        const float yawDeg = MPU6050_UpdateYaw(&yaw, &data, dtSeconds);

        /* 每帧更新偏航角，满一组仅输出最新结果，保留跨组计时基准。 */
        ++sampleCount;
        if (sampleCount < MPU6050_SAMPLES_PER_REPORT) {
            continue;
        }
        sampleCount = 0U;

        /* I8 为实时零偏，I9 为扣除零偏后的 Rx，均为 °/s，静止时也保留噪声 */
        const float correctedRx = data.rotatex - yaw.biasDps;
        UART_Printf("%.2f,%.2f,%.2f,%.1f,%.2f,%.2f,%.2f,%.3f,%.4f,%.4f\r\n",
                    data.ax, data.ay, data.az, data.temp,
                    data.rotatex, data.rotatey, data.rotatez, yawDeg,
                    yaw.biasDps, correctedRx);
    }
}
