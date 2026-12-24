#include "QTI.h"
#include <stdbool.h>
#include <stddef.h>

static QTI_Pin channels[QTI_CHANNEL_COUNT];
static bool initialized;

/**
 * 用途　系统初始化后绑定八路灰度传感器。
 * 实现　仅复制端口和引脚掩码，数字输入由 SysConfig 配置。
 * 功能　保存读取顺序，调用方无需保留数组。
 * 限制　须先调用 SYSCFG_DL_init。空指针保留原配置。
 * 输入　pins 为按 QTI1 至 QTI8 排列的八项配置。
 * 输出　无返回值。
 */
void QTI_Init(const QTI_Pin pins[QTI_CHANNEL_COUNT])
{
    if (pins == NULL) {
        return;
    }

    /* channel 为当前配置的通道下标。 */
    for (size_t channel = 0; channel < QTI_CHANNEL_COUNT; ++channel) {
        channels[channel] = pins[channel];
    }
    initialized = true;
}

/**
 * 用途　获取一次八路循迹采样。
 * 实现　按初始化顺序读取各引脚，将掩码结果归一为 0 或 1。
 * 功能　采样完成后整体写回结果，保留原始电平极性。
 * 限制　各路依次采样。未初始化或指针为空时不写入。
 * 输入　result 指向可写的 QTI_Data。
 * 输出　无返回值，QTI1 至 QTI8 分别对应数组下标 0 至 7。
 */
void QTI_Decode(QTI_Data *result)
{
    if (!initialized || result == NULL) {
        return;
    }

    uint8_t levels[QTI_CHANNEL_COUNT]; /* levels 暂存八路数字电平 */
    /* channel 为当前采样的通道下标。 */
    for (size_t channel = 0; channel < QTI_CHANNEL_COUNT; ++channel) {
        const QTI_Pin *pin = &channels[channel]; /* pin 指向当前引脚配置 */
        levels[channel] = DL_GPIO_readPins(pin->port, pin->pin) != 0U;
    }

    *result = (QTI_Data){
        .QTI1 = levels[0], .QTI2 = levels[1],
        .QTI3 = levels[2], .QTI4 = levels[3],
        .QTI5 = levels[4], .QTI6 = levels[5],
        .QTI7 = levels[6], .QTI8 = levels[7],
    };
}
