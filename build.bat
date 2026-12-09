@echo off
rem Builds build\ddraw.dll (32-bit) with the Visual Studio C++ build tools.
rem Reproducible flags: no PDB, no embedded paths or timestamps (/Brepro).
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo error: vswhere.exe not found. Install Visual Studio Build Tools with C++.
    exit /b 1
)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo error: no Visual Studio installation with C++ tools found.
    exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1

cd /d "%~dp0"
rem Intermediate files go to obj\ (they contain local paths); build\ holds only ddraw.dll.
if not exist obj mkdir obj
if not exist build mkdir build

set CFLAGS=/nologo /c /O2 /MT /W4 /WX /GS /permissive- /std:c++17 /EHs-c- /Brepro /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Foobj\
set LFLAGS=/nologo /DLL /MACHINE:X86 /Brepro /DYNAMICBASE /NXCOMPAT /DEF:src\ddraw.def /OUT:build\ddraw.dll /IMPLIB:obj\ddraw.lib

cl %CFLAGS% src\main.cpp src\proxy.cpp src\ddraw_emu.cpp src\input.cpp src\crt.cpp src\crt_menu.cpp src\largescreen.cpp src\patch.cpp src\crashlog.cpp src\log.cpp || exit /b 1
rc /nologo /fo obj\version.res src\version.rc || exit /b 1
link %LFLAGS% obj\main.obj obj\proxy.obj obj\ddraw_emu.obj obj\input.obj obj\crt.obj obj\crt_menu.obj obj\largescreen.obj obj\patch.obj obj\crashlog.obj obj\log.obj obj\version.res kernel32.lib user32.lib gdi32.lib dwmapi.lib dxguid.lib || exit /b 1

echo build ok: build\ddraw.dll
endlocal
