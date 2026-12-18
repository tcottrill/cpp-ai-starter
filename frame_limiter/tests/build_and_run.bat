@echo off
rem SPDX-License-Identifier: MIT
rem Builds and runs the frame_limiter tests with MSVC (/W4 /WX).
rem Usage: build_and_run.bat [c++17|c++20]
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

where cl >nul 2>nul && goto :vsready
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\frame_limiter_vsroot_%RANDOM%.txt"
"%VSWHERE%" -latest -prerelease -property installationPath > "%VSOUT%"
if exist "%VSOUT%" set /p VSROOT=<"%VSOUT%"
del "%VSOUT%" >nul 2>&1
if not defined VSROOT (
    echo Visual Studio not found via vswhere.
    exit /b 1
)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
:vsready

cd /d "%~dp0"
if not exist build mkdir build

cl /nologo /std:%STD% /W4 /WX /EHsc /O2 /I.. frame_limiter_tests.cpp ..\frame_limiter.cpp /Fobuild\ /Fe:build\frame_limiter_tests.exe >build\frame_limiter_tests.log
if errorlevel 1 (
    type build\frame_limiter_tests.log
    exit /b 1
)
build\frame_limiter_tests.exe
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
