@echo off
rem Builds the read-only monitor probe (tools\dev\display-probe.cpp) into %1 (default: %TEMP%\moonbow-probe).
setlocal enabledelayedexpansion
set "ROOT=%~dp0..\..\"
set "OUT=%~1"
if "%OUT%"=="" set "OUT=%TEMP%\moonbow-probe"
if not exist "%OUT%" mkdir "%OUT%"
if not defined VCINSTALLDIR (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
    call "!VSINSTALL!\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
)
cl /nologo /std:c++20 /utf-8 /EHsc /W4 /MT /O2 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00 /I"%ROOT%src" /Fo"%OUT%\\" "%ROOT%tools\dev\display-probe.cpp" "%ROOT%src\gfx\DisplayInfo.cpp" /Fe"%OUT%\display-probe.exe" /link user32.lib gdi32.lib advapi32.lib dxgi.lib || exit /b 1
echo Built %OUT%\display-probe.exe
