@echo off
rem SPDX-License-Identifier: MIT
rem Builds and runs physics2d's tests with MSVC: /W4 /WX, strict floating point.
rem Usage: build_and_run.bat [test_name]   (default: every test_*.cpp in this folder)
setlocal enabledelayedexpansion

where cl >nul 2>nul && goto :vsready
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\physics2d_vsroot_%RANDOM%.txt"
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
if not exist build mkdir build

set "TESTS=%~1"
if "%TESTS%"=="" (
    set "TESTS="
    for %%f in (test_*.cpp) do set "TESTS=!TESTS! %%~nf"
)

set "LIBSRC="
for %%f in (..\*.cpp) do set "LIBSRC=!LIBSRC! %%f"

set "RC=0"
rem Plain x64, then AVX2 (a CPU that can fuse multiply-add): both must give the stored results.
for %%a in (x64 avx2) do (
    set "ARCH="
    if "%%a"=="avx2" set "ARCH=/arch:AVX2"
    for %%t in (%TESTS%) do (
        echo === %%t %%a
        if not exist build\%%a\%%t mkdir build\%%a\%%t
        cl /nologo /std:c++17 /W4 /WX /fp:precise !ARCH! /EHsc /O2 /I.. /I..\..\math %%t.cpp !LIBSRC! /Fobuild\%%a\%%t\ /Fe:build\%%a\%%t.exe >build\%%a\%%t.log
        if errorlevel 1 (
            type build\%%a\%%t.log
            set "RC=1"
        ) else (
            build\%%a\%%t.exe
            if errorlevel 1 set "RC=1"
        )
    )
)

rem Builds that must be refused: fast maths and contraction.
echo === strict floating-point guard
for %%s in (..\det.cpp ..\collision2d.cpp guard_probe.cpp) do (
    for %%f in (/fp:fast /fp:contract) do (
        cl /nologo /std:c++17 %%f /I.. /I..\..\math /c %%s /Fobuild\refused.obj >nul 2>&1
        if errorlevel 1 (
            echo refused as required: %%s with %%f
        ) else (
            echo FAIL: %%s compiled with %%f; it must be refused
            set "RC=1"
        )
    )
)
endlocal & exit /b %RC%
