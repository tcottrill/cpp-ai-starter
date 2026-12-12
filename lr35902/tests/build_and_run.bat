@echo off
rem Builds and runs the lr35902 tests with MSVC.
rem Usage: build_and_run.bat [c++17|c++20]
rem   lr35902_tests     : the core with logging stubbed (CPU_LR35902_NO_LOG)
rem   lr35902_log_build : the core built against sys_log, as a program uses it
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\lr35902_vsroot_%RANDOM%.txt"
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

cl /nologo /std:%STD% /O2 /W4 /EHsc /utf-8 /I.. lr35902_tests.cpp /Fobuild\ /Fe:build\lr35902_tests.exe
if errorlevel 1 exit /b 1
build\lr35902_tests.exe
if errorlevel 1 exit /b 1

cl /nologo /std:%STD% /O2 /W4 /EHsc /utf-8 /I.. /I..\..\sys_log lr35902_log_build.cpp ..\cpu_lr35902.cpp ..\..\sys_log\sys_log.cpp /Fobuild\ /Fe:build\lr35902_log_build.exe
if errorlevel 1 exit /b 1
build\lr35902_log_build.exe
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
