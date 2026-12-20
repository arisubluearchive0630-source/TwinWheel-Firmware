# feature-MPU6050 代码审查清单

建议先看最近一次提交 `788d2de` 的积分和上报逻辑，再回看 `6ce67f7` 的总线与原始帧，最后核对工作区修复。下面的代码链接指向当前文件，历史实现可在工程根目录用 Git 单独查看。

| 范围 | 查看命令 | 重点 |
| --- | --- | --- |
| `788d2de` | `git show 788d2de -- Runtime src` | X 轴偏航、静止补偿、采样间隔、串口配置 |
| `6ce67f7` | `git show 6ce67f7 -- Runtime src` | 软件 IIC、量程设置、七通道解码 |
| 本轮修改 | `git diff 788d2de -- Runtime src` | 四项修复、去偏数据接口和主循环精简 |
| 新增测试 | `git status --short -uall -- tests/mpu6050` | 未跟踪的文件需单独打开，普通 `git diff` 不显示其内容 |

## 应用接口和数据含义

- [ ] [MPU6050_Init](../../Runtime/Communication/MPU6050.c#L307)　在板级初始化后保持静止，确认初始化失败时禁止取数，重新初始化成功时偏航归零。驱动独占 SysTick，其他模块不得同时改写计时配置。
- [ ] [MPU6050_Data](../../Runtime/Communication/MPU6050.h#L8)　核对 `rotatex` 扣除本帧动态零偏，`rotatey` 和 `rotatez` 扣除开机零偏。加速度含重力，温度只做单位换算。原始解码结果改用 `MPU6050_Measurement`，避免把已去偏的结果再次传给积分函数。
- [ ] [MPU6050_GetData](../../Runtime/Communication/MPU6050.c#L365)　每次主动采样，只有 `IIC_OK` 才能使用本次结果。[接口测试](test_sensor.c#L395) 逐字节核对读帧和重连失败后上一帧保持不变，并检查静止温漂期间 `rotatex` 与 `debug` 中的读数、零偏是否对应同一帧。

## 偏航解算和采样时序 · 788d2de

- [ ] [开机校准](../../Runtime/Communication/MPU6050.c#L149)　确认 512 帧都成功后才更新状态。第 8 帧掉电时，前 7 帧应全部作废。校准期间须保持静止，当前没有独立的运动检测来拒绝受污染的基线。
- [ ] [静止判定](../../Runtime/Communication/MPU6050.c#L191)　原提交用动态零偏判断是否静止，慢转会改变下一帧的判定依据。当前 `baselineRxDps` 只减开机基线，积分用的 `correctedRxDps` 才减动态零偏。检查长短均值是否在断帧后清空，静止满 0.5 s 后才允许更新零偏。
- [ ] [偏航积分](../../Runtime/Communication/MPU6050.c#L234)　确认首帧、断帧和超过 0.25 s 的间隔不积分。用 [正反向斜坡和断帧用例](test_sensor.c#L301) 同时检查转动期间是否漏算、停转后是否漂移。只看静止时的角度曲线无法区分两者。
- [ ] [采样计时](../../Runtime/Communication/MPU6050.c#L342) 和 [主循环上报](../../src/main.c#L18)　以 90 °/s、每帧 5 ms 为例，首帧只建基准，第 10 帧应为 4.05°，第 20 帧应为 8.55°。若第二组只增加 4.05°，检查上报时是否误清了时间基准。[模拟场景](test_sensor.c#L122) 在第二帧跨过 SysTick 零点，逐行期望见 [CheckReport](test_sensor.c#L224)。
- [ ] [串口配置](../../src/board.syscfg#L44)　确认接收端同步到 115200 波特，十列依次为 Ax、Ay、Az、温度、Rx、Ry、Rz、累计偏航角、动态零偏、去偏 Rx。第十列用本帧更新后的零偏计算，静止时仍可有噪声。

## 再看通信和恢复 · 6ce67f7 与工作区修复

- [ ] [总线恢复](../../Runtime/Universal/IIC.c#L111)　首次 START 检测到 SCL 高、SDA 低时才补钟。第 1 至 9 拍释放都应能发 STOP 后重试。持续拉低和拉伸超时应返回错误，重复起始失败不得重发寄存器操作。对应 [引脚模拟](test_bus.c#L136)。
- [ ] [帧布局](../../Runtime/Communication/MPU6050.c#L67)　原提交从 0x3B 读 14 字节。当前从 0x3A 读 15 字节，剥离状态后仍只交付 14 字节，陀螺仪 XYZ 的高字节偏移仍为 8、10、12。检查新帧标志、补码符号和温度换算。
- [ ] [运行中重连](../../Runtime/Communication/MPU6050.c#L373)　一次丢帧应清除计时连续性，连续三次失败才重新唤醒。重连失败继续等待，恢复后保留角度和零偏。重点复核有 NACK 和始终应答零帧两条路径。
- [ ] [栈空间](../../src/device_linker.cmd#L35)　核对实际链接使用的脚本和 `build/TexasFinalTask.map` 中的 `__STACK_SIZE`。当前预留 4096 字节。脚本只检查预留值，真实峰值还受浮点打印、中断嵌套和优化级别影响。

## 复测

在 `TexasFinalTask` 根目录运行以下命令。需要工程内的 TI 工具链和主机 GCC，可通过 `-Compiler` 指定 gcc.exe 完整路径。脚本执行固件构建和两组主机模拟，不访问串口或烧录设备。

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/mpu6050/run.ps1
```

上板时优先检查以下三点。

1. 确认安装后 X 轴竖直、正负方向正确。向两侧各转已知角度，再静置 60 秒，分别记录转动误差和停转漂移。当前算法只有 Rx 参与偏航积分，Ry、Rz 用于静止判定。
2. 在真实温升和振动下复查 [阈值](../../Runtime/Communication/MPU6050.c#L128)，尤其是 ±0.30 °/s 的零偏修正范围。极慢匀速转动仍可能与温漂混淆。
3. 用逻辑分析仪检查 PA21、PA22 的上拉、补钟和 STOP 波形，观察串口输出前后的最长采样间隔。32 MHz 下 SysTick 每 524.288 ms 回绕，单次间隔达到一个完整周期后仅凭两个计数值无法恢复实际时长。
