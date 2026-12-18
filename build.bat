@echo off
rem Student Grade Management System - one-click build for Windows (MinGW-w64 gcc in PATH)
rem Usage: double-click build.bat, or run it in cmd. Produces sms.exe and tests\test_all.exe
set SRC=src\util.c src\student.c src\storage.c src\stats.c src\analysis.c src\json.c src\config.c src\ai_client.c src\report.c src\ui.c src\web.c src\web_page.c
where gcc >nul 2>nul
if errorlevel 1 (
  echo [ERROR] gcc not found. Install MinGW-w64 ^(or use Dev-C++ / CLion / Visual Studio^) and add gcc to PATH.
  pause
  exit /b 1
)
gcc -std=c99 -O2 -Wall -Wextra -o sms.exe %SRC% src\main.c -lws2_32 -ladvapi32
if errorlevel 1 goto fail
gcc -std=c99 -O2 -Wall -Isrc -o tests\test_all.exe %SRC% tests\test_all.c -lws2_32 -ladvapi32
if errorlevel 1 goto fail
echo.
echo Build OK: sms.exe
echo Run unit tests: tests\test_all.exe
echo Start: sms.exe   (web UI: sms.exe --web)
pause
exit /b 0
:fail
echo [ERROR] Build failed.
pause
exit /b 1
