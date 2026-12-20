#include "ti_msp_dl_config.h"
#include "../Runtime/Communication/MPU6050.h"
#include "../Runtime/Universal/uart_printf.h"

#define MPU6050_SAMPLES_PER_REPORT 10U

int main(void)
{
    SYSCFG_DL_init();
    UART_Printf("Initializing MPU6050, keep still...\r\n");
    while (MPU6050_Init() != IIC_OK) {
        UART_Printf("MPU6050 init failed, retrying, keep still...\r\n");
    }

    unsigned sampleCount = 0U; /* 本轮连续成功解算的帧数 */
    while (1) {
        MPU6050_Data data; /* 本次采样的去偏数据和累计偏航角 */
        if (MPU6050_GetData(&data) != IIC_OK) {
            sampleCount = 0U;
            continue;
        }
        ++sampleCount;
        if (sampleCount < MPU6050_SAMPLES_PER_REPORT) {
            continue;
        }
        sampleCount = 0U;

        /* 保持十列协议，第 5 至 7 列为去偏前的角速度，第 10 列为去偏 Rx。 */
        UART_Printf("%.2f,%.2f,%.2f,%.1f,%.2f,%.2f,%.2f,%.3f,%.4f,%.4f\r\n",
                    data.ax, data.ay, data.az, data.temp,
                    data.debug.rxDps, data.debug.ryDps, data.debug.rzDps,
                    data.yawDeg, data.debug.biasXDps, data.rotatex);
    }
}
