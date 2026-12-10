@echo off
rem Builds and runs the stream hold-last-sample test (real mixer.cpp, in-memory device).
setlocal
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS%" >nul 2>&1
if errorlevel 1 exit /b 1
cd /d "%~dp0.."
cl /nologo /W3 /O2 /std:c++17 /EHsc /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I. /I..\util /Fo:tests\ /Fe:tests\test_mixer_stream_hold.exe tests\test_mixer_stream_hold.cpp mixer.cpp linux\audio_3d_null.cpp ..\util\sys_log.cpp
if errorlevel 1 exit /b 1
tests\test_mixer_stream_hold.exe
exit /b %ERRORLEVEL%
