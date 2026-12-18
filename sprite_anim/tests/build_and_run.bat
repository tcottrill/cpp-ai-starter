@echo off
rem SPDX-License-Identifier: MIT
rem Builds and runs sprite_anim's tests with MSVC: /W4 /WX.
rem Usage: build_and_run.bat [c++17|c++20]
rem   test_sprite_anim        : the module against the real sys_log
rem   test_sprite_anim_nolog  : sprite_anim_manager.cpp under SPRITE_ANIM_NO_LOG,
rem                             with no sys_log on the include path or in the link
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

where cl >nul 2>nul && goto :vsready
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\sprite_anim_vsroot_%RANDOM%.txt"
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
if not exist build\log mkdir build\log
if not exist build\nolog mkdir build\nolog

set "FLAGS=/nologo /std:%STD% /W4 /WX /EHsc /O2 /utf-8 /I.. /I..\..\math /I..\..\gui\third_party"
set "RC=0"

echo === test_sprite_anim %STD% (sys_log)
cl %FLAGS% /I..\..\sys_log /DSPRITE_ANIM_TEST_SYS_LOG test_sprite_anim.cpp ..\sprite_anim_manager.cpp ..\..\sys_log\sys_log.cpp /Fobuild\log\ /Fe:build\log\test_sprite_anim.exe >build\log\build_output.txt
if errorlevel 1 (
    type build\log\build_output.txt
    set "RC=1"
) else (
    build\log\test_sprite_anim.exe build\log
    if errorlevel 1 set "RC=1"
)

echo === test_sprite_anim_nolog %STD% (SPRITE_ANIM_NO_LOG)
cl %FLAGS% /DSPRITE_ANIM_NO_LOG test_sprite_anim.cpp ..\sprite_anim_manager.cpp /Fobuild\nolog\ /Fe:build\nolog\test_sprite_anim_nolog.exe >build\nolog\build_output.txt
if errorlevel 1 (
    type build\nolog\build_output.txt
    set "RC=1"
) else (
    build\nolog\test_sprite_anim_nolog.exe build\nolog
    if errorlevel 1 set "RC=1"
)

endlocal & exit /b %RC%
