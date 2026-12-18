@echo off
rem Builds and runs the gb_psg tests with MSVC.
rem   gb_psg_tests : hand-written checks of the GBA model (no data needed)
rem   GB sound ROMs: when the environment variable GB_EMULATOR_DIR names the
rem                  folder of the author's Game Boy emulator, its test
rem                  runner is built with gb_apu.cpp here (GbApu over gb_psg)
rem                  and run on sound.txt (Blargg dmg_sound and cgb_sound on
rem                  both models). Compare with that project's own runner:
rem                  the results must be the same (40 of 52 on 2026-12-12; the
rem                  other 12 are the tests for the other model).
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT (
    echo Visual Studio not found via vswhere.
    exit /b 1
)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1

cd /d "%~dp0"
if not exist build mkdir build

cl /nologo /std:c++17 /O2 /W4 /EHsc /I.. gb_psg_tests.cpp ..\gb_psg.cpp /Fobuild\ /Fe:build\gb_psg_tests.exe
if errorlevel 1 exit /b 1
build\gb_psg_tests.exe
if errorlevel 1 exit /b 1

if not defined GB_EMULATOR_DIR (
    echo GB_EMULATOR_DIR is not set: GB sound ROM check skipped.
    exit /b 0
)
set "GB=%GB_EMULATOR_DIR%"
if not exist "%GB%\gb_test_runner.cpp" (
    echo %GB% not found: GB sound ROM check skipped.
    exit /b 0
)
rem The GB sources are copied out, so "gb_apu.h" next to them is this folder's.
if exist build\gameboy rmdir /s /q build\gameboy
mkdir build\gameboy
copy /y "%GB%\gameboy\*.cpp" build\gameboy >nul
copy /y "%GB%\gameboy\*.h" build\gameboy >nul
copy /y gb_apu.h build\gameboy >nul
copy /y gb_apu.cpp build\gameboy >nul
cl /nologo /std:c++17 /O2 /W3 /EHsc /Ibuild\gameboy /I.. /I"%GB%\cpu_cores" /I"%GB%\system" ^
   /Fobuild\ /Fe:build\gb_test_runner_psg.exe ^
   "%GB%\cpu_cores\cpu_lr35902.cpp" build\gameboy\gb_cart.cpp build\gameboy\gb_timer.cpp ^
   build\gameboy\gb_serial.cpp build\gameboy\gb_ppu.cpp build\gameboy\gb_joypad.cpp ^
   build\gameboy\gb_apu.cpp build\gameboy\gb_system.cpp ..\gb_psg.cpp "%GB%\system\sys_log.cpp" ^
   "%GB%\gb_test_runner.cpp" "%GB%\system\png_loader.cpp" "%GB%\system\zip_reader.cpp" > build\gb_build.log 2>&1
if errorlevel 1 ( type build\gb_build.log & exit /b 1 )
pushd "%GB%"
"%~dp0build\gb_test_runner_psg.exe" --gate "%~dp0sound.txt" -j 8
popd
exit /b 0
