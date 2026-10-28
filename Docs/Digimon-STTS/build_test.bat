@echo off
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cl /nologo /EHsc /Fe:test_load.exe test_load.c >build.log 2>&1
if exist test_load.exe (echo BUILD OK) else (type build.log)
