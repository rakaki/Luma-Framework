@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d "%~dp0"
cl /nologo /O2 /W1 sendkey.c /Fe:sendkey.exe user32.lib >nul
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
echo OK
