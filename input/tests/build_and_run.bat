@echo off
rem Builds and runs every test of the joystick library with MSVC, compiles each
rem Windows source of the library on its own, and links and runs the headless
rem smoke program. Returns nonzero if anything fails.
rem Usage: build_and_run.bat [c++17|c++20]
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\joyinput_vsroot_%RANDOM%.txt"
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
set "CL_OPTS=/nologo /std:%STD% /W4 /EHsc /utf-8 /I.. /I..\..\stick_shape"
set "SRCS=..\Joystick.cpp ..\joy_log.cpp ..\joy_shape_pass.cpp ..\device_class.cpp ..\pad_db.cpp ..\pad_map.cpp ..\..\stick_shape\stick_shape.cpp"

echo === Compiling each Windows source on its own ===
for %%F in (%SRCS%) do (
    cl %CL_OPTS% /c %%F /Fobuild\ || set "FAILED=1"
)

echo === Building tests ===
cl %CL_OPTS% test_device_class.cpp ..\device_class.cpp /Fobuild\ /Fe:build\test_device_class.exe
if errorlevel 1 set "FAILED=1"

cl %CL_OPTS% test_joy_shape_pass.cpp ..\joy_shape_pass.cpp ..\..\stick_shape\stick_shape.cpp /Fobuild\ /Fe:build\test_joy_shape_pass.exe
if errorlevel 1 set "FAILED=1"

cl %CL_OPTS% pad_map_tests.cpp ..\pad_map.cpp /Fobuild\ /Fe:build\pad_map_tests.exe
if errorlevel 1 set "FAILED=1"

cl %CL_OPTS% test_joy_log.cpp ..\joy_log.cpp /Fobuild\ /Fe:build\test_joy_log.exe
if errorlevel 1 set "FAILED=1"

cl %CL_OPTS% joystick_smoke.cpp %SRCS% /Fobuild\ /Fe:build\joystick_smoke.exe /link user32.lib
if errorlevel 1 set "FAILED=1"

echo === Running ===
for %%T in (test_device_class test_joy_shape_pass pad_map_tests test_joy_log joystick_smoke) do (
    if exist build\%%T.exe (
        echo --- %%T ---
        build\%%T.exe
        if errorlevel 1 set "FAILED=1"
    ) else (
        echo %%T.exe was not built.
        set "FAILED=1"
    )
)

if "%FAILED%"=="0" (echo ALL PASSED) else (echo FAILED)
endlocal & exit /b %FAILED%
