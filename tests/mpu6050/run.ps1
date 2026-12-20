# 从工程根目录运行 powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/mpu6050/run.ps1
# 依赖工程内 TI 工具链和主机 GCC。可用 -Compiler 指定 gcc.exe 的完整路径，不连接开发板。
param([string]$Compiler = 'gcc.exe')
$ErrorActionPreference = 'Stop'
$originalPath = $env:Path # 保存调用方的工具搜索路径
$originalTemp = $env:TEMP # 保存构建前的 TEMP 目录
$originalTmp = $env:TMP   # 保存构建前的 TMP 目录
Push-Location (Join-Path $PSScriptRoot '../..')
try {
    # 优先使用指定的编译器，其次检查本机 Red Panda C++ 的默认安装目录。
    $compilerCommand = Get-Command $Compiler -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if (!$compilerCommand -and $Compiler -eq 'gcc.exe') {
        $bundledGcc = Join-Path $env:ProgramFiles 'RedPanda-Cpp/mingw64/bin/gcc.exe' # 备用编译器路径
        $compilerCommand = Get-Command $bundledGcc -CommandType Application -ErrorAction SilentlyContinue
    }
    if (!$compilerCommand) {
        throw '找不到主机 GCC。请用 -Compiler 指定 gcc.exe 的完整路径。'
    }
    $gcc = $compilerCommand.Source # 主机编译器绝对路径
    $env:Path = "$(Split-Path $gcc);$env:Path"

    # 固件仍使用正式 SysConfig 和链接脚本。核实最终分配的栈空间。
    & ./tools/build.ps1
    if (!(Select-String -Path build/TexasFinalTask.map -Pattern '^00001000\s+__STACK_SIZE\s*$' -Quiet)) {
        throw 'Expected a 4096-byte stack in the TI linker map.'
    }
    Write-Host 'PASS stack: 4096 bytes'

    # 测试单独编译，只有主机版本用模拟引脚和时钟替换板级配置。
    $testOutput = 'build/host-tests' # 隔离主机和目标板产物
    New-Item -ItemType Directory -Force $testOutput | Out-Null
    $flags = @('-std=c11', '-Wall', '-Wextra', '-Werror', '-O2', '-I.', '-Itests/mpu6050') # 共用主机编译参数
    & $gcc @flags tests/mpu6050/test_bus.c Runtime/Universal/IIC.c -o "$testOutput/test_bus.exe"
    if ($LASTEXITCODE -ne 0) { throw 'IIC test build failed.' }
    & "$testOutput/test_bus.exe"
    if ($LASTEXITCODE -ne 0) { throw 'IIC test failed.' }

    & $gcc @flags -Dmain=RunFirmware -c src/main.c -o "$testOutput/main.o"
    if ($LASTEXITCODE -ne 0) { throw 'Firmware entry build failed.' }
    # 传感器用例链接固件主循环、实际驱动和串口格式化代码，IIC 由用例模拟。
    $sensorInputs = @(
        'tests/mpu6050/test_sensor.c'
        "$testOutput/main.o"
        'Runtime/Communication/MPU6050.c'
        'Runtime/Universal/uart_printf.c'
    )
    & $gcc @flags @sensorInputs -lm -o "$testOutput/test_sensor.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Sensor test build failed.' }
    & "$testOutput/test_sensor.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Sensor test failed.' }
} finally {
    $env:Path = $originalPath
    $env:TEMP = $originalTemp
    $env:TMP = $originalTmp
    Pop-Location
}
