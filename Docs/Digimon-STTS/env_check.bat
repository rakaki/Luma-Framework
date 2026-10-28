@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (echo VCVARS FAILED & exit /b 1)
echo --- cl ---
cl 2>&1 | findstr /C:"Version"
echo --- cmake ---
"C:\Users\da7\AppData\Local\Python\pythoncore-3.14-64\Scripts\cmake.exe" --version | findstr /C:"cmake version"
echo --- ninja ---
where ninja 2>nul
echo --- sdk ---
echo INCLUDE=%INCLUDE% | findstr /C:"10.0" >nul && echo SDK OK
