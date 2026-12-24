#include "ti_msp_dl_config.h"
#include "../Runtime/Communication/MPU6050.h"
#include "../Runtime/Movement/QTI.h"
#include "../Runtime/Universal/delay_us.h"
#include "../Runtime/Universal/uart_printf.h"

#define QTI_REPORT_DELAY_US 50000U
#define ENABLE_MPU6050_INIT 0 /* 单独测试 QTI 时跳过 MPU6050 的阻塞重试 */

static const QTI_Pin qtiPins[QTI_CHANNEL_COUNT] = {
    {QTI_Group_QTI1_PORT, QTI_Group_QTI1_PIN}, // 你猜猜是什么
    {QTI_Group_QTI2_PORT, QTI_Group_QTI2_PIN}, // 你猜猜是什么
    {QTI_Group_QTI3_PORT, QTI_Group_QTI3_PIN}, // 你猜猜是什么
    {QTI_Group_QTI4_PORT, QTI_Group_QTI4_PIN}, // 你猜猜是什么
    {QTI_Group_QTI5_PORT, QTI_Group_QTI5_PIN}, // 你猜猜是什么
    {QTI_Group_QTI6_PORT, QTI_Group_QTI6_PIN}, // 你猜猜是什么
    {QTI_Group_QTI7_PORT, QTI_Group_QTI7_PIN}, // 你猜猜是什么
    {QTI_Group_QTI8_PORT, QTI_Group_QTI8_PIN}, // 你猜猜是什么
};

MPU6050_Data mpu6050_data;
QTI_Data qti_data;

/**
 * 用途　调试八路灰度传感器的数字输出。
 * 实现　调用 QTI_Decode 采样，再通过 UART_Printf 发送一行。
 * 功能　更新 qti_data，按 QTI1 至 QTI8 顺序输出空格分隔的电平。
 * 限制　须先初始化 QTI 和串口，发送会阻塞，失败时不重试。
 * 输入　无参数。
 * 输出　无返回值。
 */
static void QTI_PrintReadings(void)
{
    QTI_Decode(&qti_data);
    UART_Printf("%d %d %d %d %d %d %d %d\r\n",
                qti_data.QTI1, qti_data.QTI2, qti_data.QTI3, qti_data.QTI4,
                qti_data.QTI5, qti_data.QTI6, qti_data.QTI7, qti_data.QTI8);
}

int main(void)
{
    SYSCFG_DL_init();
    QTI_Init(qtiPins);
    UART_Printf("Initializing MPU6050, keep still...\r\n");
#if ENABLE_MPU6050_INIT
    while (MPU6050_Init() != IIC_OK)
    {
        UART_Printf("MPU6050 init failed, retrying, keep still...\r\n");
    }
#endif

    while (1)
    {
        QTI_PrintReadings();
        delay_us(QTI_REPORT_DELAY_US);
    }
}
