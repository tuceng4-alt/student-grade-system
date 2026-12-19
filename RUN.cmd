@echo off
setlocal
cd /d "%~dp0"

rem Build automatically when sms.exe has not been generated yet.
if not exist "sms.exe" (
    echo [INFO] sms.exe was not found. Trying to build with build.bat ...
    call "%~dp0build.bat"
    if not exist "sms.exe" exit /b 1
)

sms.exe data\demo.csv
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
    echo.
    echo [INFO] Program exited with code %RC%.
    pause
)
exit /b %RC%
