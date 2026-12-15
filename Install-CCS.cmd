@echo off
cd /d "%~dp0"
if exist "ccs\ccs\tools\compiler" goto build
set "setup=%CD%\downloads\CCS_21.1.0.00012_win\ccs_setup_21.1.0.00012.exe"
if not exist "%setup%" exit /b 1
start /wait "" "%setup%" --mode unattended --prefix "%CD%\ccs" --enable-components PF_MSPM0
if errorlevel 1 goto failed
:build
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools\build.ps1
if errorlevel 1 goto failed
echo Build complete.
pause
exit /b 0
:failed
echo Installation or build failed.
pause
exit /b 1
