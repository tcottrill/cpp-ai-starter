@echo off
rem Builds and runs the window module tests with MSVC.
rem Usage: build_and_run.bat [monitor_select folder]
rem   Default monitor_select folder: ..\..\monitor_select (the shared layout).
rem   In a program that keeps monitor_select.* beside the module, pass "..".
setlocal
set "MONSEL=%~dp0..\..\monitor_select"
if not "%~1"=="" set "MONSEL=%~f1"
if not exist "%MONSEL%\monitor_select.cpp" (
    echo monitor_select.cpp not found in "%MONSEL%"
    exit /b 1
)

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere.exe not found & exit /b 1)
set "VSINSTALL="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (echo No Visual Studio with the C++ x64 tools was found & exit /b 1)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

cd /d "%~dp0"
if not exist build mkdir build
set "M=%~dp0.."
set "CL_COMMON=/nologo /EHsc /std:c++17 /W4 /MD /O2 /DNOMINMAX /I"%M%" /I"%M%\win32" /I"%MONSEL%" /Fo:build\"
set "FAILED=0"

cl %CL_COMMON% window_layout_test.cpp "%M%\window_layout.cpp" /Fe:build\window_layout_test.exe >nul
if errorlevel 1 (echo BUILD FAILED: window_layout_test & exit /b 1)
build\window_layout_test.exe
if errorlevel 1 set "FAILED=1"

cl %CL_COMMON% window_args_test.cpp "%M%\window_args.cpp" /Fe:build\window_args_test.exe >nul
if errorlevel 1 (echo BUILD FAILED: window_args_test & exit /b 1)
build\window_args_test.exe
if errorlevel 1 set "FAILED=1"

cl %CL_COMMON% sys_window_hygiene_test.cpp /Fe:build\sys_window_hygiene_test.exe >nul
if errorlevel 1 (echo BUILD FAILED: a neutral header pulled in a platform header & exit /b 1)
build\sys_window_hygiene_test.exe
if errorlevel 1 set "FAILED=1"

cl %CL_COMMON% window_keys_test.cpp /Fe:build\window_keys_test.exe >nul
if errorlevel 1 (echo BUILD FAILED: window_keys_test & exit /b 1)
build\window_keys_test.exe
if errorlevel 1 set "FAILED=1"

cl %CL_COMMON% /DUNICODE /D_UNICODE window_host.cpp "%M%\window_layout.cpp" "%M%\window_args.cpp" "%M%\win32\*.cpp" "%MONSEL%\monitor_select.cpp" /Fe:build\window_host.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shcore.lib dwmapi.lib >nul
if errorlevel 1 (echo BUILD FAILED: window_host & exit /b 1)
python window_probe.py host "%~dp0build\window_host.exe"
if errorlevel 1 set "FAILED=1"

if "%FAILED%"=="1" (echo SOME TESTS FAILED & exit /b 1)
echo All window module tests passed.
exit /b 0
