@echo off
rem Builds and runs the layered_settings unit test, then removes the build output.
setlocal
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
cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ..\layered_settings.cpp test_layered_settings.cpp /Fe:test_layered_settings.exe /Fo:.\
if errorlevel 1 exit /b 1
"%~dp0test_layered_settings.exe"
set "RC=%errorlevel%"
del /q *.obj test_layered_settings.exe 2>nul
exit /b %RC%
