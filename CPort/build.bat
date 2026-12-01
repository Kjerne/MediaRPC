@echo off
rem Build the C++/Qt port. Needs VS 2022 (MSVC) + Qt 6.8 msvc2022_64.
rem Usage: build.bat [Debug|Release] [build dir]   (default Release, "build")
rem Parallel work uses its own build dir, e.g. build.bat Debug build-emby
setlocal
set CFG=%1
if "%CFG%"=="" set CFG=Release
set BDIR=%2
if "%BDIR%"=="" set BDIR=build
if "%QT_ROOT_DIR%"=="" set QT_ROOT_DIR=C:\Qt\6.8.3\msvc2022_64

call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
cmake -S . -B %BDIR% -G Ninja -DCMAKE_BUILD_TYPE=%CFG% || exit /b 1
cmake --build %BDIR% || exit /b 1
echo.
echo Built: %~dp0%BDIR%\MediaRPC.exe
