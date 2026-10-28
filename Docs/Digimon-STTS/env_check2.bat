@echo off
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
echo int main(){ return 0; } > _t.cpp
cl /nologo /EHsc _t.cpp > _t.log 2>&1
if exist _t.exe (echo CL BUILD OK) else (echo CL BUILD FAILED & type _t.log)
del /q _t.obj _t.exe _t.cpp _t.log 2>nul
