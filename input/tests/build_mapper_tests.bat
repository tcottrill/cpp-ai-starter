@echo off
rem Builds and runs the input mapper tests with MSVC, then compiles (without
rem running) the native backend and the ini wrapper, then repeats the tests
rem with g++ in WSL when WSL has one.
rem Usage: build_mapper_tests.bat [c++17|c++20]
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\mapper_vsroot_%RANDOM%.txt"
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
set "SRC=..\input_mapper.cpp ..\input_names.cpp ..\input_settings_menu.cpp"

rem --- tests (core, names, menu only: no rawinput, joystick or ini) ---
cl /nologo /std:%STD% /W4 /EHsc /utf-8 /I.. mapper_tests.cpp %SRC% /Fobuild\ /Fe:build\mapper_tests.exe
if errorlevel 1 exit /b 1

rem --- compile-only: the two files that touch other libraries ---
cl /nologo /std:%STD% /W4 /EHsc /utf-8 /c /I.. /I..\..\rawinput ..\input_backend_native.cpp /Fobuild\input_backend_native.obj
if errorlevel 1 exit /b 1
cl /nologo /std:%STD% /W4 /EHsc /utf-8 /c /I.. /I..\..\inifile ..\input_mapper_ini.cpp /Fobuild\input_mapper_ini.obj
if errorlevel 1 exit /b 1

build\mapper_tests.exe
if errorlevel 1 set "FAILED=1"

rem --- g++ in WSL, if present ---
rem WSL starts in the current Windows directory (tests\), so relative paths work.
where wsl >nul 2>&1
if errorlevel 1 goto nowsl
wsl which g++ >nul 2>&1
if errorlevel 1 goto nogxx
wsl g++ -std=c++17 -Wall -Wextra -I.. mapper_tests.cpp ../input_mapper.cpp ../input_names.cpp ../input_settings_menu.cpp -o /tmp/mapper_tests_gcc
if errorlevel 1 set "FAILED=1"
wsl /tmp/mapper_tests_gcc
if errorlevel 1 set "FAILED=1"
goto done
:nowsl
echo WSL not found; g++ run skipped.
goto done
:nogxx
echo g++ not found in WSL; g++ run skipped.
:done

endlocal & exit /b %FAILED%
