@echo off
rem Builds and runs the rawinput tests with MSVC.
rem Usage: build_and_run.bat [c++17|c++20]
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\rawinput_vsroot_%RANDOM%.txt"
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

set "FAILED=0"

cl /nologo /std:%STD% /W4 /EHsc /utf-8 /I.. test_device_names.cpp ..\device_names.cpp /Fobuild\ /Fe:build\test_device_names.exe
if errorlevel 1 exit /b 1

cl /nologo /std:%STD% /W4 /EHsc /utf-8 /I.. rawinput_tests.cpp ..\rawinput.cpp ..\device_names.cpp /Fobuild\ /Fe:build\rawinput_tests.exe /link user32.lib advapi32.lib hid.lib cfgmgr32.lib
if errorlevel 1 exit /b 1

build\test_device_names.exe
if errorlevel 1 set "FAILED=1"

build\rawinput_tests.exe
if errorlevel 1 set "FAILED=1"

endlocal & exit /b %FAILED%
