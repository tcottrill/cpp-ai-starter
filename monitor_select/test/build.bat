@echo off
setlocal
rem Locate Visual Studio via vswhere (pushd avoids cmd's nested-quote stripping).
set "VSWHERE_DIR=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%VSWHERE_DIR%\vswhere.exe" (
	echo vswhere.exe not found in "%VSWHERE_DIR%"
	exit /b 1
)
pushd "%VSWHERE_DIR%"
for /f "usebackq delims=" %%i in (`.\vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
popd
if not defined VSROOT (
	echo Visual Studio with C++ tools not found
	exit /b 1
)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0"
cl /nologo /std:c++17 /EHsc /W4 ..\monitor_select.cpp monsel_list.cpp user32.lib /Fe:monsel_list.exe /Fo:.\
exit /b %errorlevel%
