@echo off
rem Builds and runs the arm7tdmi tests with MSVC.
rem Usage: build_and_run.bat [c++17|c++20] [sst_runner arguments...]
rem   arm7tdmi_tests : hand-written checks (no data needed)
rem   sst_runner     : the SingleStepTests suite (run fetch_sst.ps1 first)
setlocal
set "STD=c++17"
if /i "%~1"=="c++17" ( set "STD=c++17" & shift )
if /i "%~1"=="c++20" ( set "STD=c++20" & shift )

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\arm7tdmi_vsroot_%RANDOM%.txt"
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

if exist arm7tdmi_tests.cpp (
    cl /nologo /std:%STD% /O2 /W4 /EHsc /utf-8 /I.. arm7tdmi_tests.cpp ..\arm7tdmi.cpp /Fobuild\ /Fe:build\arm7tdmi_tests.exe
    if errorlevel 1 exit /b 1
    build\arm7tdmi_tests.exe
    if errorlevel 1 exit /b 1
)

cl /nologo /std:%STD% /O2 /W4 /EHsc /utf-8 /I.. sst_runner.cpp ..\arm7tdmi.cpp /Fobuild\ /Fe:build\sst_runner.exe
if errorlevel 1 exit /b 1
build\sst_runner.exe %1 %2 %3 %4 %5 %6 %7 %8 %9
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
