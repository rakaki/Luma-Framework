@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (echo VCVARS FAILED & exit /b 1)

set ROOT=C:\Users\da7\dev\luma-fw
set INT=%ROOT%\Binaries\Intermediate\_Template-x64-Publishing-Release
set OUT=%ROOT%\Binaries\x64-Publishing-Release
set NGX=%ROOT%\Source\External\NGX
if not exist "%INT%" mkdir "%INT%"
if not exist "%OUT%" mkdir "%OUT%"
cd /d "%ROOT%\Source\Games\_Template"
if errorlevel 1 (echo CD FAILED & exit /b 1)

cl /c /I"%ROOT%\Source\External\NVAPI" /I"%NGX%" /I..\..\External\reshade /Zi /nologo /W1 /WX- /diagnostics:column /O2 /D UNICODE /D _UNICODE /D ENABLE_NVAPI=1 /D ENABLE_NGX=1 /D _WINDLL /D _WINDOWS /D NDEBUG /Zc:preprocessor /Gm- /EHsc /MD /GS /fp:precise /Zc:wchar_t /Zc:forScope /Zc:inline /Zc:rvalueCast /GR /std:c++latest /Fo"%INT%\\" /Fd"%INT%\vc143.pdb" /external:W1 /Gd /TP /FI../../../Shaders/_Template/Includes/GameCBuffers.hlsl /FC /bigobj /utf-8 /Zc:strictStrings /Zc:threadSafeInit /D "PROJECT_NAME=\"_Template\"" ..\..\Core\unity_build.cpp main.cpp
if errorlevel 1 (echo CL FAILED & exit /b 1)

cl /c /nologo /W1 /O2 /MD /TC /D _WINDLL /D _WINDOWS /D NDEBUG /Fo"%INT%\\" /Fd"%INT%\vc143.pdb" ..\..\External\reshade\deps\minhook\src\buffer.c ..\..\External\reshade\deps\minhook\src\hook.c ..\..\External\reshade\deps\minhook\src\trampoline.c ..\..\External\reshade\deps\minhook\src\hde\hde64.c
if errorlevel 1 (echo MINHOOK CL FAILED & exit /b 1)

link /OUT:"%OUT%\Luma-_Template.addon" /INCREMENTAL:NO /NOLOGO /LIBPATH:"%ROOT%\Source\External\NVAPI\amd64" /LIBPATH:"%NGX%\libs" nvapi64.lib nvsdk_ngx_d.lib /MANIFEST /manifest:embed /DEBUG:FULL /PDB:"%OUT%\Luma-_Template.pdb" /TLBID:1 /DYNAMICBASE /NXCOMPAT /IMPLIB:"%OUT%\Luma-_Template.lib" /MACHINE:X64 /DLL "%INT%\unity_build.obj" "%INT%\main.obj" "%INT%\buffer.obj" "%INT%\hook.obj" "%INT%\trampoline.obj" "%INT%\hde64.obj"
if errorlevel 1 (echo LINK FAILED & exit /b 1)

echo BUILD OK
