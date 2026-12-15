$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot)
$cli=(Get-Item ccs/ccs/utils/sysconfig_*/sysconfig_cli.bat).FullName; & $cli --compiler ticlang --product "$PWD/sdk/.metadata/product.json" --output "$PWD/build/pincheck" "$PWD/hardware/pincheck.syscfg"
if ($LASTEXITCODE -ne 0){throw 'SysConfig failed'}
$cc=(Get-Item ccs/ccs/tools/compiler/*/bin/tiarmclang.exe | Select-Object -First 1).FullName
& $cc -mcpu=cortex-m0plus -mthumb -mfloat-abi=soft -std=c11 -Ibuild/pincheck -Isdk/source -Isdk/source/third_party/CMSIS/Core/Include '@build/pincheck/device.opt' -fsyntax-only build/pincheck/ti_msp_dl_config.c
if ($LASTEXITCODE -ne 0){throw 'Generated C failed'}
Write-Host 'Pin plan validated (no flash)'
