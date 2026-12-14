@echo off
rem SPDX-License-Identifier: MIT
rem Builds and runs the steam module tests with MSVC. No Steamworks SDK and no
rem Steam client are needed.
rem Usage: build_and_run.bat [c++17|c++20]
rem   steam_null_tests  : steam.cpp with the null driver (the no-Steam build)
rem   steam_logic_tests : steam.cpp with a fake driver (every rule the module owns)
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\steam_vsroot_%RANDOM%.txt"
"%VSWHERE%" -latest -prerelease -property installationPath > "%VSOUT%"
if exist "%VSOUT%" set /p VSROOT=<"%VSOUT%"
del "%VSOUT%" >nul 2>&1
if not defined VSROOT (
    echo Visual Studio not found via vswhere.
    exit /b 1
)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1

cd /d "%~dp0"
if not exist build mkdir build

cl /nologo /std:%STD% /O2 /W4 /EHsc /utf-8 /I.. steam_null_tests.cpp ..\steam.cpp ..\steam_driver_null.cpp /Fobuild\ /Fe:build\steam_null_tests.exe
if errorlevel 1 exit /b 1
build\steam_null_tests.exe
if errorlevel 1 exit /b 1

cl /nologo /std:%STD% /O2 /W4 /EHsc /utf-8 /I.. steam_logic_tests.cpp ..\steam.cpp /Fobuild\ /Fe:build\steam_logic_tests.exe
if errorlevel 1 exit /b 1
build\steam_logic_tests.exe
if errorlevel 1 exit /b 1

echo SKIP: real backend (phase 2, needs STEAMWORKS_SDK)
endlocal & exit /b 0
