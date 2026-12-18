#include "ti_msp_dl_config.h"
#include "../Runtime/Communication/MPU6050.h"
#include "../Runtime/Universal/delay_us.h"
#include "../Runtime/Universal/uart_printf.h"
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

    // 在这里编写执行逻辑
    while (1)
    {
        MPU6050_RawFrame frame; /* 当前帧的 14 个原始字节 */
        status = MPU6050_ReadRaw(&frame);
        if (status != IIC_OK)
            continue; // 读取失败喵
        /* 同一帧换算得到的七个物理量 */
        const MPU6050_Data data = MPU6050_DecodeRaw(&frame);
        UART_Printf("%.6f,%.6f,%.6f,%.1f,%.6f,%.6f,%.6f\r\n",
                    data.ax, data.ay, data.az, data.temp,
                    data.rotatex, data.rotatey, data.rotatez);
    }
}
