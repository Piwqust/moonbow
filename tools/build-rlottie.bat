@echo off
rem Compiles third_party\rlottie into third_party\rlottie\lib\<config>\rlottie.lib.
rem build.bat and tests\build-tests.bat call it (with the MSVC environment set up) when that file is missing.
rem Usage: tools\build-rlottie.bat release^|debug^|asan
setlocal enabledelayedexpansion
set "ROOT=%~dp0..\"
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=release"
set "RL=%ROOT%third_party\rlottie"
set "OUT=%RL%\lib\%CONFIG%"
set "OBJ=%OUT%\obj"
if not exist "%OBJ%" mkdir "%OBJ%"

rem __SSE2__: its faster fills; MSVC has SSE2 on x64 but not the macro.
set "CFLAGS=/nologo /c /MP /std:c++17 /utf-8 /EHsc /W0 /Gy /Gw /DNOMINMAX /D__SSE2__ /DLOT_STATIC /DLOTTIE_THREAD_SAFE /D_CRT_SECURE_NO_WARNINGS"
if /i "%CONFIG%"=="debug" (
    set "CFLAGS=!CFLAGS! /Od /Z7 /MTd /D_DEBUG"
) else if /i "%CONFIG%"=="asan" (
    set "CFLAGS=!CFLAGS! /O1 /Z7 /MT /DNDEBUG /fsanitize=address"
) else (
    set "CFLAGS=!CFLAGS! /O2 /Z7 /MT /DNDEBUG"
)

set "RSP=%OBJ%\sources.rsp"
if exist "%RSP%" del "%RSP%"
for /r "%RL%\src" %%f in (*.cpp) do echo "%%f">>"%RSP%"

echo Compiling rlottie (%CONFIG%), once...
cl %CFLAGS% /I"%RL%\inc" /I"%RL%\src\lottie" /I"%RL%\src\vector" /I"%RL%\src\vector\pixman" /I"%RL%\src\vector\freetype" /I"%RL%\src\vector\stb" /Fo"%OBJ%\\" @"%RSP%" >"%OBJ%\build.log" 2>&1
if errorlevel 1 (
    type "%OBJ%\build.log" | findstr /i /c:"error"
    echo rlottie did not compile, see %OBJ%\build.log
    exit /b 1
)
lib /nologo /OUT:"%OUT%\rlottie.lib" "%OBJ%\*.obj" >nul || exit /b 1
del /q "%OBJ%\*.obj" >nul
echo Built %OUT%\rlottie.lib
