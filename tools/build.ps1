param([switch]$ConfigOnly)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)
$root = $PWD.Path
$tools = "$root\ccs"
$compiler = (Get-Item "$tools\ccs\tools\compiler\ti-cgt-armllvm_*\bin\tiarmclang.exe" | Select-Object -First 1).FullName
$syscfg = (Get-Item "$tools\ccs\utils\sysconfig_*\sysconfig_cli.bat" | Select-Object -First 1).FullName
if (!$compiler -or !$syscfg) { throw 'Missing CCS Arm Clang or SysConfig.' }
$cg = Split-Path (Split-Path $compiler)
$src = "$root\sdk\source"
$cmsis = "$src\third_party\CMSIS\Core\Include"
$out = "$root\build"
New-Item -ItemType Directory -Force $out,"$root\.local\tmp" | Out-Null
$env:TEMP = $env:TMP = "$root\.local\tmp"
Push-Location $out
try {
  & $syscfg --compiler ticlang --product "$root\sdk\.metadata\product.json" --output . "$root\src\board.syscfg"
  if ($LASTEXITCODE -ne 0) { throw 'SysConfig failed' }
  if ($ConfigOnly) {return}
  $flags = @('-mcpu=cortex-m0plus','-march=thumbv6m','-mthumb','-mfloat-abi=soft','-std=c11','-gdwarf-3','-O0','-Wall',"-I$out","-I$root\src","-I$cmsis","-I$src",'@device.opt')
  $files = @(Get-ChildItem "$root\src","$root\Runtime" -Filter *.c -Recurse) + @(Get-ChildItem $out -Filter *.c)
  if (!($files.Name -match '^startup_')) { $files += Get-Item "$src\ti\devices\msp\m0p\startup_system_files\ticlang\startup_mspm0g350x_ticlang.c" }
  $objs = @()
  foreach ($file in $files) {
    $obj = $file.BaseName + '.obj'
    if ($obj -in $objs) {throw "Repeated C filename: $obj"}
    Write-Host "CC $($file.Name)"
    & $compiler @flags -c $file.FullName -o $obj
    if ($LASTEXITCODE -ne 0) {throw "Compile error: $file"}
    $objs += $obj
  }
  & $compiler '-mcpu=cortex-m0plus' '-mthumb' '-mfloat-abi=soft' '-Wl,-u,_c_int00' @objs '-ldevice.cmd.genlibs' "-L$src" '-L.' "$root\src\device_linker.cmd" '-Wl,-m,TexasFinalTask.map' '-Wl,--rom_model' '-Wl,--warn_sections' "-L$cg\lib" '-llibc.a' -o TexasFinalTask.out
  if ($LASTEXITCODE -ne 0) { throw 'Link failed' }
  Write-Host "OK: $out\TexasFinalTask.out"
} finally {Pop-Location}

