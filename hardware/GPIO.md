# 车控母板 GPIO 约定 v0.4（待实测）

基于 **亚博智能 MSPM0G3507 核心板**（实物照片 + 本地 SysConfig 1.29.2 的 LQFP-64(PM) 器件数据逐脚核对）。
配套布局图见同目录 board-v04.html。丝印 A21 = PA21、B24 = PB24，与芯片 GPIO 名一一对应。

## 固定与保留

- 烧录：核心板 Type-C + BSL / NRST 按键（官方教程流程）。不做 SWD 座；SWD 脚 PA19/PA20 没有引到两排排针。
- 调试串口：PA10 = UART0 TX，PA11 = UART0 RX。来自核心板左端金手指焊盘（GND / PA10 / PA11 / 3V3）→ J6（XH2.54-4P）。
- MPU6050：SCL = A21（PA21），SDA = A22（PA22）。这两脚没有 I2C0/I2C1 硬件复用，必须软件 I2C（SCL 推挽，SDA 切方向模拟开漏，上拉至 3.3V）。
- A18（PA18）保留给 BSL，不分配；RST 为专用复位脚。不要给 A18 加电容或强下拉。
- PA0 / PA1 是开漏（OD）脚：只能灌电流，不能推挽输出高。本表 A00 只做按键输入（必须外部 10k 上拉），A01 备用。
- 其余 IO 均为 3.3V 电平（无 5V 容忍）。灰度、编码器、OLED、MPU6050 必须 3.3V 供电或输出 ≤3.3V。
- 共 34 根可用 GPIO：排针 32 根 + 金手指 PA10/PA11；已分配 32 根，A18 保留，A01 备用。

## 上排 20 脚（靠近车头一侧，左 → 右）

| 丝印 | GPIO | 分配 | 备注 |
|---|---|---|---|
| GND | — | 地 | |
| GND | — | 地 | |
| 3V3 | — | 3.3V 轨 | |
| A27 | PA27 | 左编码器 B | 可配 TIMG8.CCP1（QEI） |
| A26 | PA26 | 左编码器 A | 可配 TIMG8.CCP0（QEI） |
| A25 | PA25 | 右编码器 B | GPIO 输入 |
| A24 | PA24 | 右编码器 A | GPIO 输入 |
| A23 | PA23 | 按键 K1 | 按下接地，10k 上拉 |
| B24 | PB24 | DRV8701 nSLEEP | 两片共用，100k 下拉 |
| B20 | PB20 | 蜂鸣器 BZ1 | 经三极管驱动（可选 TIMA0.CCP2 PWM） |
| A22 | PA22 | MPU6050 SDA | 软件 I²C（切方向模拟开漏） |
| A21 | PA21 | MPU6050 SCL | 软件 I²C（推挽） |
| B19 | PB19 | 右电流 SO_R | ADC1.6 |
| B18 | PB18 | 电池电压 VBAT_S | ADC1.5（100k/10k 分压 + 100nF） |
| A18 | PA18 | BSL 保留 | 不接外设 |
| A17 | PA17 | 左电流 SO_L | ADC1.2 |
| A16 | PA16 | OLED SDA | I2C1.SDA（mode 4） |
| A15 | PA15 | OLED SCL | I2C1.SCL（mode 4） |
| A14 | PA14 | DRV8701 nFAULT | 两片开漏线或，10k 上拉 3.3V |
| 5V | — | 5V 轨 | |

## 下排 20 脚（靠近车尾一侧，左 → 右）

| 丝印 | GPIO | 分配 | 备注 |
|---|---|---|---|
| A00 | PA0 | 按键 K4 | OD 脚，仅输入，必须外部上拉 |
| A01 | PA1 | 备用 | OD 脚；可选接 MPU6050 INT 或第二路 nFAULT |
| A28 | PA28 | 按键 K2 | 按下接地，10k 上拉 |
| RST | NRST | 复位脚 | 非 GPIO |
| A31 | PA31 | 按键 K3 | 按下接地，10k 上拉 |
| A02 | PA2 | 灰度 S1 | 数字输入 |
| A07 | PA7 | 灰度 S2 | 数字输入 |
| B02 | PB2 | 灰度 S3 | 数字输入 |
| B03 | PB3 | 灰度 S4 | 数字输入 |
| A08 | PA8 | 灰度 S5 | 数字输入 |
| A09 | PA9 | 灰度 S6 | 数字输入 |
| B06 | PB6 | 灰度 S7 | 数字输入 |
| B07 | PB7 | 灰度 S8 | 数字输入 |
| B08 | PB8 | 左电机方向 DIR_L → DRV8701 PH | GPIO 输出 |
| B09 | PB9 | 右电机方向 DIR_R → DRV8701 PH | GPIO 输出 |
| A12 | PA12 | 左电机 PWM_L → DRV8701 EN | TIMG0.CCP0（mode 4），20 kHz |
| A13 | PA13 | 右电机 PWM_R → DRV8701 EN | TIMG0.CCP1（mode 5），20 kHz |
| 5V | — | 5V 轨 | |
| GND | — | 地 | |
| 3.3V | — | 3.3V 轨 | |

## 左端金手指焊盘（竖排，紧邻 FPC 座）

| 丝印 | 分配 |
|---|---|
| GND | 地 |
| PA10 | UART0 TX → J6（2 脚） |
| PA11 | UART0 RX → J6（3 脚） |
| 3V3 | 3.3V → J6（4 脚） |

## 连接器线序（画封装前按此标 1 脚）

| 位号 | 模块 | 类型 | 1 → N |
|---|---|---|---|
| J1 | 灰度阵列（前缘，S1 车左 → S8 车右） | XH2.54-10P | 1 3V3 · 2 GND · 3–10 S1–S8（PA2 PA7 PB2 PB3 PA8 PA9 PB6 PB7） |
| J2 | 左编码器 | XH2.54-4P | 1 3V3 · 2 GND · 3 A PA26 · 4 B PA27 |
| J3 | 右编码器 | XH2.54-4P | 1 3V3 · 2 GND · 3 A PA24 · 4 B PA25 |
| J4 | 电池输入 | XH2.54-2P | 1 VBAT+ · 2 GND → F1 保险 → Q1 防反接 → S1 总开关 → VM |
| J5 | OLED（可空置） | XH2.54-4P | 1 GND · 2 3V3 · 3 SCL PA15 · 4 SDA PA16（以模块丝印为准） |
| J6 | 调试串口 | XH2.54-4P | 1 GND · 2 PA10 TX · 3 PA11 RX · 4 3V3 |
| M1 | 左电机 | XH2.54-4P（2+2 并联） | U3 全桥输出 SH1/SH2 |
| M2 | 右电机 | XH2.54-4P（2+2 并联） | U4 全桥输出 SH1/SH2 |
| U2 | MPU6050 模块座 | 2×4 排母 | VCC 3V3 · GND · SCL A21 · SDA A22；INT 不接 |
| K1–K4 | 按键 | 直插 | PA23 · PA28 · PA31 · PA0（按下接地，外部 10k 上拉） |
| BZ1 | 蜂鸣器 | 直插 | PB20 经 NPN/2N7002 + 1k 驱动，加续流二极管 |

## DRV8701E 要点（保守默认值，需按电机实测复核）

- 必须买 **DRV8701E**（PH/EN 接口：PWM 接 EN 14 脚，方向接 PH 15 脚）。DRV8701P 是 IN1/IN2 接口，不兼容本表。
- 每路：1 片 DRV8701E + 4×NMOS 全桥 + 50 mΩ 1% 2512（2–3 W）采样电阻。
- VREF：AVDD（4.8V）经 2 kΩ / 3.3 kΩ 分压 ≈3.0V → ICHOP ≈ (3.0−0.05)/(20×0.05) ≈ 2.95A；SO ≈ 1 V/A + 50 mV 偏置。
- IDRIVE：200 kΩ 到 GND（25 mA 源 / 50 mA 灌）；不要短接 AVDD（会关闭高侧 VDS 保护）。VDS 阈值内部固定，无外置 VDS 电阻。
- 电容：VM 0.1 µF + ≥10 µF；VCP–VM 1 µF；CPH–CPL 0.1 µF；AVDD、DVDD 各 1 µF（各自独立）。VM 入口 220–470 µF 电解。
- nSLEEP 内部约 115k 下拉，外部再加 100k 下拉；nFAULT 开漏，10k 上拉到 3.3V，约 3 ms 自动重试（固件用边沿中断）。
- EN=0 是低侧刹车，nSLEEP=0 才是高阻；启动顺序：EN=0、PH 定好 → 上 VM → 等 ≥2 ms → 拉高 nSLEEP → 等 1 ms → 升 PWM。
- PowerPAD 焊到 GND 铜皮并打散热过孔；SP/SN 从采样电阻两端单独引（开尔文）。
- 电源：3S 锂电满电 12.6V → F1 → Q1 → S1 → VM；VM → U5 Buck 5V → 核心板 5V 脚 + 5V 外设；3V3 暂由核心板板载 LDO 供外设（投板前核载）。

## 待实测 / 待核实

- 亚博板载 D1/D2 两颗 LED 占用哪两个 GPIO（若占排针脚，需改表）。
- BSL 按键是否真的接 PA18（万用表通断确认）。
- FPC 座（官方文案为 TFT 彩屏接口）是否与某个排针脚并联；本设计不用它。
- Type-C 的 USB 转串口桥（CH340？）是否占 PA10/PA11；J6 外接模块时避免与板载串口同时驱动 TX。
- 核心板 3V3 LDO 型号与带载能力；5V 排针是输入还是输出、与 USB 同接是否会反灌。
- 编码器输出类型/电平（需 3.3V 兼容）；电机额定/堵转电流 → 复核 RSENSE 与 M1/M2 的 XH2.54-4P 并联载流（XH 单针约 3A）。
- PA2 的 mode 0 是 SYSCTL.ROSC：SysConfig 时钟保持默认（不用外部 ROSC）即可；PA7/PA9 不要打开 CLK_OUT/RTC_OUT 到这些脚。
- 不要启用 VREF 外部参考脚（PA21 是 VREF−，会和 MPU6050 SCL 冲突）。
