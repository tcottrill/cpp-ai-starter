@echo off
rem SPDX-License-Identifier: MIT
rem Builds and runs the gui module's native tests with MSVC, from this
rem repository's sources only (gui plus the sibling modules math, sys_log,
rem utf8conv, input, inifile, window headers, vk_core headers).
rem
rem Steps, each printed with its result; exit code 0 only if all pass:
rem   1. check_standalone.py: no engine, OS or renderer include in the wrong
rem      file, every include resolves under the include-path contract.
rem   2. gen_gui_spirv.py --check: gui_spirv.h against a rebuild with
rem      glslangValidator and glslc (SKIP when they are not installed).
rem   3. run_suites.py: every native suite, then the mutation / removal
rem      proofs (each disables one behaviour in a copy of one source and
rem      requires the named assertion to fail).
rem
rem Usage: build_and_run.bat [c++17|c++20] [noproof]   (default c++17, with proofs)
rem Needs: Visual Studio with the C++ tools, Python 3 on PATH, and arial.ttf in
rem the Windows font folder (or GUI_TEST_FONT set to another .ttf file).
rem No GPU and no window are used. Build output is in tests\build\.
setlocal
set "STD=c++17"
set "PROOF="
for %%a in (%*) do (
	if /i "%%a"=="c++17" set "STD=c++17"
	if /i "%%a"=="c++20" set "STD=c++20"
	if /i "%%a"=="noproof" set "PROOF=--no-proof"
)

set "VSWHERE_DIR=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%VSWHERE_DIR%\vswhere.exe" (
	echo vswhere.exe not found in "%VSWHERE_DIR%"
	exit /b 1
)
set "VSROOT="
pushd "%VSWHERE_DIR%"
for /f "usebackq delims=" %%i in (`.\vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
popd
if not defined VSROOT (
	echo Visual Studio with C++ tools not found
	exit /b 1
)
rem vcvars64.bat looks vswhere up on PATH and prints an error if it is missing.
set "PATH=%PATH%;%VSWHERE_DIR%"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

cd /d "%~dp0"

echo ===== check_standalone.py =====
python check_standalone.py
if errorlevel 1 (
	echo FAIL check_standalone
	exit /b 1
)

echo.
echo ===== gen_gui_spirv.py --check =====
python ..\shaders\gen_gui_spirv.py --check
set "RC=%errorlevel%"
set "SHADER_SKIPPED="
if "%RC%"=="77" (
	set "SHADER_SKIPPED=1"
	echo SKIP shader check: glslangValidator or glslc not found
) else if not "%RC%"=="0" (
	echo FAIL shader check: exit code %RC%
	exit /b 1
)

echo.
echo ===== native suites (%STD%) =====
python run_suites.py %STD% %PROOF%
set "RC=%errorlevel%"
if not "%RC%"=="0" (
	echo SOME GUI TESTS FAILED
	exit /b 1
)
if defined SHADER_SKIPPED (echo All gui tests passed ^(shader check skipped: no shader compiler found^).) else (echo All gui tests passed.)
exit /b 0
