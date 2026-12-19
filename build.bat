@echo off
rem Builds build\Moonbow.exe with MSVC. Usage: build.bat [release|debug|fast|asan]
rem Set MOONBOW_OUT to build into another folder (parallel builds in worktrees).
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=release"

if not exist "%ROOT%third_party\mpv\include\mpv\client.h" (
    echo libmpv not found. Run: powershell -ExecutionPolicy Bypass -File tools\fetch-libmpv.ps1
    exit /b 1
)
if not exist "%ROOT%third_party\libtorrent\include\libtorrent\session.hpp" (
    echo libtorrent not found. Run: powershell -ExecutionPolicy Bypass -File tools\fetch-libtorrent.ps1
    exit /b 1
)

if not exist "%ROOT%third_party\webview2\WebView2LoaderStatic.lib" (
    echo WebView2 SDK not found. Run: powershell -ExecutionPolicy Bypass -File tools\fetch-webview2.ps1
    exit /b 1
)

if not defined VCINSTALLDIR (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
    if not defined VSINSTALL (
        echo Visual Studio with C++ tools not found.
        exit /b 1
    )
    call "!VSINSTALL!\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
)

rem The torrent engine: libtorrent, compiled once per configuration (a few minutes the first time).
set "LTCONF=%CONFIG%"
if /i "%CONFIG%"=="fast" set "LTCONF=release"
set "LTLIB=%ROOT%third_party\libtorrent\lib\%LTCONF%\torrent.lib"
if not exist "%LTLIB%" call "%ROOT%tools\build-libtorrent.bat" %LTCONF% || exit /b 1
rem These change libtorrent's class layouts: tools\build-libtorrent.bat compiles it with the same.
set "TORRENT=/DBOOST_ALL_NO_LIB /DBOOST_ASIO_ENABLE_CANCELIO /DBOOST_ASIO_NO_DEPRECATED /DTORRENT_DISABLE_LOGGING /external:I"%ROOT%third_party\libtorrent\include" /external:I"%ROOT%third_party\boost" /external:W0"

rem Vector animations: rlottie, compiled once per configuration too, and the WebView2 SDK.
set "RLLIB=%ROOT%third_party\rlottie\lib\%LTCONF%\rlottie.lib"
if not exist "%RLLIB%" call "%ROOT%tools\build-rlottie.bat" %LTCONF% || exit /b 1
set "ANIM=/DLOT_STATIC /external:I"%ROOT%third_party\rlottie\inc" /external:I"%ROOT%third_party\webview2\include""

set "OUT=%ROOT%build"
if defined MOONBOW_OUT set "OUT=%MOONBOW_OUT%"
set "OBJ=%OUT%\obj\%CONFIG%"
if not exist "%OBJ%" mkdir "%OBJ%"

rem Every .cpp under src (object files share one folder, so basenames must be unique).
rem They go to a response file: on the command line the list outgrows cmd's 8191-character
rem limit when the checkout path is long (worktrees).
set "RSP=%OBJ%\sources.rsp"
if exist "%RSP%" del "%RSP%"
set "LINKRSP=%OBJ%\linkobjs.rsp"
if exist "%LINKRSP%" del "%LINKRSP%"

set "CFLAGS=/nologo /std:c++20 /utf-8 /EHsc /W4 /permissive- /Zc:__cplusplus /MP /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00 /I"%ROOT%src" /I"%ROOT%third_party\mpv\include" %TORRENT% %ANIM%"
rem The exe's own imports come from System32 only (0x800 = LOAD_LIBRARY_SEARCH_SYSTEM32), so a DLL
rem planted next to a setup in Downloads never loads; src\main.cpp does the same for the delayed ones.
set "LFLAGS=/SUBSYSTEM:WINDOWS /MANIFEST:NO /DYNAMICBASE /NXCOMPAT /DEPENDENTLOADFLAG:0x800"
rem Graphics, codecs, shell, network and UI Automation DLLs load on first use, not before wWinMain (faster first paint).
rem Not propsys, bcrypt and iphlpapi: libmpv and Windows load them at start anyway, with a search that
rem looks beside the exe first. A static import comes earlier, from System32, and they are reused.
set "LFLAGS=%LFLAGS% /DELAYLOAD:d3d11.dll /DELAYLOAD:d2d1.dll /DELAYLOAD:dwrite.dll /DELAYLOAD:dcomp.dll /DELAYLOAD:oleaut32.dll /DELAYLOAD:imm32.dll /DELAYLOAD:shlwapi.dll /DELAYLOAD:winhttp.dll /DELAYLOAD:crypt32.dll /DELAYLOAD:uiautomationcore.dll /DELAYLOAD:dbghelp.dll /DELAYLOAD:cabinet.dll /DELAYLOAD:version.dll /DELAYLOAD:ws2_32.dll /DELAYLOAD:mswsock.dll /DELAYLOAD:xmllite.dll /DELAYLOAD:sspicli.dll"
if /i "%CONFIG%"=="debug" (
    set "CFLAGS=%CFLAGS% /Od /Zi /MTd /D_DEBUG"
    set "LFLAGS=%LFLAGS% /DEBUG"
    set "DLLFLAGS=/DEBUG"
) else if /i "%CONFIG%"=="asan" (
    rem AddressSanitizer, for test runs; needs the C++ AddressSanitizer component of Visual Studio.
    set "CFLAGS=%CFLAGS% /O1 /Zi /MT /DNDEBUG /fsanitize=address"
    set "LFLAGS=%LFLAGS% /DEBUG /INCREMENTAL:NO"
    set "DLLFLAGS=/DEBUG /INCREMENTAL:NO"
) else if /i "%CONFIG%"=="fast" (
    rem Incremental dev build: no /GL or /LTCG; recompiles only sources newer than their .obj or headers.
    set "CFLAGS=%CFLAGS% /O2 /Gw /MT /DNDEBUG /Zi"
    set "LFLAGS=%LFLAGS% /DEBUG"
    set "DLLFLAGS=/DEBUG"
) else (
    rem /Zi and /DEBUG only add Moonbow.pdb, which crash dumps need; /OPT:REF,ICF keep the exe as small.
    set "CFLAGS=%CFLAGS% /O2 /GL /Gw /MT /DNDEBUG /Zi"
    set "LFLAGS=%LFLAGS% /LTCG /OPT:REF /OPT:ICF /DEBUG"
    set "DLLFLAGS=/LTCG /OPT:REF /OPT:ICF /DEBUG"
)
rem uiautomationcore.lib comes before windowsapp.lib, whose API-set imports of it would load at startup.
set "LIBS=user32.lib gdi32.lib advapi32.lib shell32.lib shlwapi.lib ole32.lib oleaut32.lib uuid.lib dwmapi.lib imm32.lib windowscodecs.lib propsys.lib d3d11.lib dxgi.lib d2d1.lib dwrite.lib dcomp.lib uiautomationcore.lib windowsapp.lib winhttp.lib crypt32.lib bcrypt.lib dbghelp.lib version.lib ws2_32.lib mswsock.lib iphlpapi.lib xmllite.lib delayimp.lib"

if /i "%CONFIG%"=="fast" goto :fast_build

rem src\thumbs is MoonbowThumbs.dll, built below.
for /r "%ROOT%src" %%f in (*.cpp) do (
    set "F=%%f"
    if "!F:\src\thumbs\=!"=="!F!" echo "%%f">>"%RSP%"
)
rc /nologo /i "%ROOT%res" /fo "%OBJ%\app.res" "%ROOT%res\app.rc" || exit /b 1
cl %CFLAGS% /Fo"%OBJ%\\" /Fd"%OBJ%\\" @"%RSP%" "%OBJ%\app.res" /Fe"%OUT%\Moonbow.exe" /link %LFLAGS% "%LTLIB%" "%RLLIB%" "%ROOT%third_party\webview2\WebView2LoaderStatic.lib" %LIBS% || exit /b 1

rem Explorer's thumbnail provider for audio (src\thumbs); it reuses the exe's tag reader objects.
if not exist "%OBJ%\thumbs" mkdir "%OBJ%\thumbs"
cl %CFLAGS% /LD /Fo"%OBJ%\thumbs\\" /Fd"%OBJ%\thumbs\\" "%ROOT%src\thumbs\ThumbProvider.cpp" "%OBJ%\TagReader.obj" "%OBJ%\Json.obj" "%OBJ%\Paths.obj" /Fe"%OUT%\MoonbowThumbs.dll" /link %DLLFLAGS% /NOIMPLIB /NOEXP user32.lib gdi32.lib advapi32.lib shell32.lib shlwapi.lib ole32.lib uuid.lib windowscodecs.lib d2d1.lib || exit /b 1
copy /y "%ROOT%third_party\mpv\libmpv-2.dll" "%OUT%\" >nul || exit /b 1
goto :done_build

:fast_build
powershell -NoProfile -ExecutionPolicy Bypass -Command "$q = [char]34; $src = '%ROOT%src'; $obj = '%OBJ%'; $hdrMax = (Get-ChildItem -Path $src -Recurse -Include *.h,*.inc -File | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc; $cpps = Get-ChildItem -Path $src -Recurse -Filter *.cpp -File | Where-Object { $_.FullName -notlike '*\src\thumbs\*' }; $compile = @(); $objs = @(); foreach ($f in $cpps) { $o = Join-Path $obj ($f.BaseName + '.obj'); $objs += ($q + $o + $q); $need = -not (Test-Path $o); if (-not $need) { $oi = Get-Item $o; if ($oi.Length -eq 0 -or $f.LastWriteTimeUtc -gt $oi.LastWriteTimeUtc -or ($hdrMax -and $hdrMax -gt $oi.LastWriteTimeUtc)) { $need = $true } }; if ($need) { $compile += ($q + $f.FullName + $q) } }; [IO.File]::WriteAllLines('%RSP%', $compile, [Text.UTF8Encoding]::new($false)); [IO.File]::WriteAllLines('%LINKRSP%', $objs, [Text.UTF8Encoding]::new($false))" || exit /b 1
set "NEED_RC=1"
if exist "%OBJ%\app.res" (
    powershell -NoProfile -ExecutionPolicy Bypass -Command "$resT = (Get-Item '%OBJ%\app.res').LastWriteTimeUtc; $maxRes = (Get-ChildItem -Path '%ROOT%res' -Recurse -File | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc; if ($maxRes -le $resT) { exit 0 } else { exit 1 }" && set "NEED_RC=0"
)
if "!NEED_RC!"=="1" (
    rc /nologo /i "%ROOT%res" /fo "%OBJ%\app.res" "%ROOT%res\app.rc" || exit /b 1
)
for %%A in ("%RSP%") do set "RSP_SIZE=%%~zA"
if !RSP_SIZE! GTR 0 (
    cl /c %CFLAGS% /Fo"%OBJ%\\" /Fd"%OBJ%\\" @"%RSP%" || exit /b 1
)
link /nologo @"%LINKRSP%" "%OBJ%\app.res" /OUT:"%OUT%\Moonbow.exe" %LFLAGS% "%LTLIB%" "%RLLIB%" "%ROOT%third_party\webview2\WebView2LoaderStatic.lib" %LIBS% || exit /b 1
if not exist "%OBJ%\thumbs" mkdir "%OBJ%\thumbs"
set "NEED_THUMBS=1"
if exist "%OUT%\MoonbowThumbs.dll" (
    powershell -NoProfile -ExecutionPolicy Bypass -Command "$dt = (Get-Item '%OUT%\MoonbowThumbs.dll').LastWriteTimeUtc; $hdrMax = (Get-ChildItem -Path '%ROOT%src' -Recurse -Include *.h,*.inc -File | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc; $deps = @((Get-Item '%ROOT%src\thumbs\ThumbProvider.cpp'),(Get-Item '%OBJ%\TagReader.obj'),(Get-Item '%OBJ%\Json.obj'),(Get-Item '%OBJ%\Paths.obj')); $stale = ($deps | Where-Object { $_.LastWriteTimeUtc -gt $dt }).Count -gt 0 -or ($hdrMax -and $hdrMax -gt $dt); if (-not $stale) { exit 0 } else { exit 1 }" && set "NEED_THUMBS=0"
)
if "!NEED_THUMBS!"=="1" (
    cl %CFLAGS% /LD /Fo"%OBJ%\thumbs\\" /Fd"%OBJ%\thumbs\\" "%ROOT%src\thumbs\ThumbProvider.cpp" "%OBJ%\TagReader.obj" "%OBJ%\Json.obj" "%OBJ%\Paths.obj" /Fe"%OUT%\MoonbowThumbs.dll" /link %DLLFLAGS% /NOIMPLIB /NOEXP user32.lib gdi32.lib advapi32.lib shell32.lib shlwapi.lib ole32.lib uuid.lib windowscodecs.lib d2d1.lib || exit /b 1
)
if not exist "%OUT%\libmpv-2.dll" copy /y "%ROOT%third_party\mpv\libmpv-2.dll" "%OUT%\" >nul || exit /b 1

:done_build
if /i "%CONFIG%"=="asan" copy /y "%VCToolsInstallDir%bin\Hostx64\x64\clang_rt.asan_dynamic-x86_64.dll" "%OUT%\" >nul
echo Built %OUT%\Moonbow.exe (%CONFIG%)
