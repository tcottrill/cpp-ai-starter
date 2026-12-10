@echo off
rem Builds and runs the soundbar widening regression test.
rem See docs/audio-soundbar-widening.md before changing what it checks.
setlocal
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS%" >nul 2>&1
if errorlevel 1 exit /b 1
cd /d "%~dp0.."
cl /nologo /W4 /O2 /std:c++17 /EHsc /I. /Fo:tests\ /Fe:tests\test_mono_stereo_width.exe tests\test_mono_stereo_width.cpp
if errorlevel 1 exit /b 1
tests\test_mono_stereo_width.exe
exit /b %ERRORLEVEL%
