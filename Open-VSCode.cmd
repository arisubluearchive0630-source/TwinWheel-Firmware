@echo off
cd /d "%~dp0"
call code --new-window --user-data-dir "%CD%\.local\vscode" "%CD%" "%CD%\src\main.c"
