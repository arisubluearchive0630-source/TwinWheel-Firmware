# TexasFinalTask · MSPM0G3507

目标为 LP-MSPM0G3507，使用 C、TI Arm Clang、SysConfig 和 DriverLib。初始程序源自 TI MSPM0 SDK 2.11.00.07 的 gpio_toggle_output，使用 GPIOB 22、26、27 和测试引脚 16。自制板请先核对引脚与电路。

## 使用

1. 仅首次安装时运行 Install-CCS.cmd，确认 TI 发布者的 Windows 授权。安装完成后脚本会自动编译。
2. 双击 Open-VSCode.cmd。VS Code 使用项目内 .local/vscode 保存用户数据，复用已有的全局扩展。
3. 修改 src/main.c，按 Ctrl+Shift+B 构建。硬件配置来自 src/board.syscfg，build 下的生成文件会被更新，请勿直接修改。
4. 按 F5 选择 TI | MSPM0G3507 (XDS110)。任务会先编译同一套源码，再通过 TI 官方 CCStudio OpenOCD 启动调试。程序为 build/TexasFinalTask.out，链接布局见 build/TexasFinalTask.map。Ctrl+Shift+B 只编译，F5 会写入目标板 Flash。

## 直接在 VS Code 调试

- 请打开 TexasFinalTask 根目录。使用官方 CCStudio 扩展包，首次打开等 Installing dependencies 结束。当前工程用任务和 launch.json 驱动，无需从 StartHub 另建项目，也不用打开 CCS 桌面版。
- 将 LP-MSPM0G3507 的调试 USB 口用数据线接到电脑。Ctrl+Shift+P → Tasks: Run Task → MSPM0: Check XDS110 可检查探针。若为 0，先检查数据线和调试端口。调试器只能由一个程序占用。
- 打开 src/main.c，在循环内 DL_GPIO_togglePins 调用行按 F9。F5 启动并停在 main，再按 F5 运行至断点。F10 单步跳过，F11 进入函数，Shift+F5 结束调试。修改后结束旧会话再按 F5。
- 编译使用 -O0 与 DWARF 3，暂停 CPU 会影响实时控制，调电机前先断开驱动使能。Flash 中有需要保留的程序时不要按 F5。
- 若改用自制板或其他调试器，先核对芯片、引脚、供电与 SWD 接线。本配置针对 MSPM0G3507 和 XDS110。
- [TI 官方扩展说明](https://marketplace.visualstudio.com/items?itemName=ti-development-tools.ccstudio)

## 隔离与维护

- TI 官方插件自动安装的工具位于用户目录 %LOCALAPPDATA%/Texas Instruments/CCSVSC/resources。launch.json 指向 debug_1_0_0，若插件升级并移除该目录，请同步更新路径。

- CCS 放在 ccs，SDK 位于 sdk，项目不要求修改系统 PATH。Windows 安装器可能写入驱动、缓存和卸载信息。移除时先通过 Windows 卸载这里的 CCS。
- SDK 是 TI 官方 GitHub 仓库的稀疏检出，固定到 e6793f41ce464fe78f03f100e715d5e30b43f25a。需要更多示例时，在项目根目录运行 git -C sdk sparse-checkout add examples/nortos/LP_MSPM0G3507/driverlib。
- [CCS 下载](https://www.ti.com/tool/CCSTUDIO) · [SDK 仓库](https://github.com/TexasInstruments/mspm0-sdk)

## 头文件诊断

工作区根目录应为 TexasFinalTask。编译前需先生成 build/ti_msp_dl_config.h，可直接按 Ctrl+Shift+B。如果编辑器仍保留旧诊断，请在命令面板运行 C/C++: Reset IntelliSense Database，再用 C/C++: Log Diagnostics 查看当前编译器和 includePath。升级 TI 编译器时同步更新 .vscode/c_cpp_properties.json 中的版本路径。
