@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"
if not exist "bin\mmdc-c.exe" call build.bat
if errorlevel 1 goto :pause_error
if not exist "bin\mmdc-c.exe" goto :pause_error
"bin\mmdc-c.exe" %*
if errorlevel 1 goto :pause_error
exit /b 0
:pause_error
echo.
echo [mmdc-c] The viewer exited with an error. See the messages above.
pause
exit /b 1
