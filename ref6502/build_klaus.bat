@echo off
rem Build ref6502 with the Klaus functional-test runner and run it.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere.exe not found & exit /b 1)
set "VSINSTALL="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (echo No Visual Studio with the C++ x64 tools was found & exit /b 1)
if "%VSCMD_ARG_TGT_ARCH%"=="" call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
if not exist 6502_functional_test.bin (
  echo 6502_functional_test.bin is missing. Get bin_files\6502_functional_test.bin from
  echo https://github.com/Klaus2m5/6502_65C02_functional_tests and put it in this folder.
  exit /b 1
)
cl /nologo /W4 /std:c11 /O2 /Fe:klaus_test.exe klaus_test.c ref6502.c || exit /b 1
.\klaus_test.exe 6502_functional_test.bin
