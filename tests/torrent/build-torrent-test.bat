@echo off
rem Builds build-tests\torrent_test.exe and runs it: the torrent engine against a seeder on
rem 127.0.0.1 (no internet). Needs tools\fetch-libtorrent.ps1 once.
rem Usage: tests\torrent\build-torrent-test.bat [build-only]
setlocal enabledelayedexpansion
set "ROOT=%~dp0..\..\"

if not defined VCINSTALLDIR (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
    if not defined VSINSTALL (
        echo Visual Studio with C++ tools not found.
        exit /b 1
    )
    call "!VSINSTALL!\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
)

if not exist "%ROOT%third_party\libtorrent\lib\release\torrent.lib" call "%ROOT%tools\build-libtorrent.bat" release || exit /b 1

set "OUT=%ROOT%build-tests"
set "OBJ=%OUT%\obj\torrent"
if not exist "%OBJ%" mkdir "%OBJ%"
if not exist "%OUT%\.gitignore" (echo *)> "%OUT%\.gitignore"

rem The /D line matches TORRENT_DEFINES in build.bat.
set "CFLAGS=/nologo /std:c++20 /utf-8 /EHsc /W4 /WX /permissive- /Zc:__cplusplus /O2 /MT /DNDEBUG /MP /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00"
set "CFLAGS=%CFLAGS% /DBOOST_ALL_NO_LIB /DBOOST_ASIO_ENABLE_CANCELIO /DBOOST_ASIO_NO_DEPRECATED /DTORRENT_DISABLE_LOGGING"

cl %CFLAGS% /I"%ROOT%src" /external:I"%ROOT%third_party\libtorrent\include" /external:I"%ROOT%third_party\boost" /external:W0 /Fo"%OBJ%\\" "%ROOT%tests\torrent\torrent_test.cpp" "%ROOT%src\torrent\TorrentEngine.cpp" "%ROOT%src\torrent\TorrentDisk.cpp" "%ROOT%src\torrent\TorrentSource.cpp" "%ROOT%src\core\Json.cpp" "%ROOT%src\core\Log.cpp" "%ROOT%src\core\Paths.cpp" "%ROOT%src\library\MediaTypes.cpp" /Fe"%OUT%\torrent_test.exe" /link /SUBSYSTEM:CONSOLE "%ROOT%third_party\libtorrent\lib\release\torrent.lib" user32.lib gdi32.lib shell32.lib shlwapi.lib ole32.lib propsys.lib uuid.lib advapi32.lib bcrypt.lib crypt32.lib ws2_32.lib mswsock.lib iphlpapi.lib || exit /b 1

if /i "%~1"=="build-only" exit /b 0
"%OUT%\torrent_test.exe" "%OUT%\torrent-scratch"
exit /b %errorlevel%
