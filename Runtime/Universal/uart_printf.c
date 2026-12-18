#include "uart_printf.h"
#include "ti_msp_dl_config.h"
#include <stdarg.h>
#include <stdio.h>

/**
 * 用途：初始化串口后向电脑打印调试信息。
 * 实现：用 va_list 读取可变参数，交给 vsnprintf 格式化。
 * 功能：通过 UART0 逐字节阻塞发送，不自动换行。
 * 限制：格式化失败或超过 127 字节时整条不发送，串口忙时等待。
 * 输入：format 为有效的 C 格式字符串，后续参数须与格式匹配。
 * 输出：返回发送的字节数，格式化失败或超长时返回 -1。
 */
int UART_Printf(const char *format, ...)
{
    char message[128];  /* 发送缓冲区，预留字符串结束符 */
    va_list arguments;  /* 可变参数列表，供格式化读取 */

    va_start(arguments, format);
    /* 文本长度，按字节计算，不含结束符 */
    int length = vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);

    if (length < 0 || length >= (int)sizeof(message)) {
        return -1;
    }

    /* 字节下标，依次取出待发送字符 */
    for (int index = 0; index < length; ++index) {
        DL_UART_Main_transmitDataBlocking(UART_CH340_INST, (uint8_t)message[index]);
    }
    return length;
}
