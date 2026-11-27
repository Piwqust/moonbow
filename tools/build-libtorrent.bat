@echo off
rem Compiles third_party\libtorrent into third_party\libtorrent\lib\<config>\torrent.lib.
rem build.bat calls it (with the MSVC environment set up) when that file is missing.
rem Usage: tools\build-libtorrent.bat release^|debug^|asan
setlocal enabledelayedexpansion
set "ROOT=%~dp0..\"
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=release"
set "LT=%ROOT%third_party\libtorrent"
set "OUT=%LT%\lib\%CONFIG%"
set "OBJ=%OUT%\obj"
if not exist "%OBJ%" mkdir "%OBJ%"

rem The first line of defines must match TORRENT_DEFINES in build.bat: they change class layouts.
set "DEFS=/DBOOST_ALL_NO_LIB /DBOOST_ASIO_ENABLE_CANCELIO /DBOOST_ASIO_NO_DEPRECATED /DTORRENT_DISABLE_LOGGING"
set "DEFS=%DEFS% /DTORRENT_BUILDING_LIBRARY /DBOOST_EXCEPTION_DISABLE /DBOOST_ASIO_HAS_STD_CHRONO /D_SCL_SECURE_NO_DEPRECATE /D_CRT_SECURE_NO_DEPRECATE"
set "CFLAGS=/nologo /c /MP /std:c++20 /utf-8 /EHsc /permissive- /Zc:__cplusplus /bigobj /W0 /Gy /Gw /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00"
if /i "%CONFIG%"=="debug" (
    set "CFLAGS=!CFLAGS! /Od /Z7 /MTd /D_DEBUG"
) else if /i "%CONFIG%"=="asan" (
    set "CFLAGS=!CFLAGS! /O1 /Z7 /MT /DNDEBUG /fsanitize=address"
) else (
    set "CFLAGS=!CFLAGS! /O2 /MT /DNDEBUG"
)

rem Object files share one folder: the source folders have no two files of the same name.
set "RSP=%OBJ%\sources.rsp"
if exist "%RSP%" del "%RSP%"
for %%d in (src src\kademlia src\ed25519 deps\try_signal) do (
    for %%f in ("%LT%\%%d\*.cpp") do echo "%%f">>"%RSP%"
)

echo Compiling libtorrent (%CONFIG%), once...
cl %CFLAGS% %DEFS% /I"%LT%\include" /I"%LT%\deps\try_signal" /external:I"%ROOT%third_party\boost" /external:W0 /Fo"%OBJ%\\" @"%RSP%" >"%OBJ%\build.log" 2>&1
if errorlevel 1 (
    type "%OBJ%\build.log" | findstr /i /c:"error"
    echo libtorrent did not compile, see %OBJ%\build.log
    exit /b 1
)
lib /nologo /OUT:"%OUT%\torrent.lib" "%OBJ%\*.obj" >nul || exit /b 1
del /q "%OBJ%\*.obj" >nul
echo Built %OUT%\torrent.lib
