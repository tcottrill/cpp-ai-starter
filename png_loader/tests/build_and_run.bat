@echo off
rem Builds and runs the PNG loader tests with MSVC (needs ..\..\zip_reader).
rem Usage: build_and_run.bat [c++17|c++20]
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\png_loader_vsroot_%RANDOM%.txt"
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

cl /nologo /std:%STD% /W4 /EHsc /utf-8 /I.. /I..\..\zip_reader png_loader_tests.cpp ..\png_loader.cpp ..\..\zip_reader\zip_reader.cpp /Fobuild\ /Fe:build\png_loader_tests.exe
if errorlevel 1 exit /b 1

build\png_loader_tests.exe
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
