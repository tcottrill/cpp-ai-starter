@echo off
rem Builds and runs the OGG/MP3 loading test (real mixer.cpp, stb_vorbis, minimp3).
rem Usage: build_mixer_decode.bat <file.ogg> <file.mp3>
rem Paths are for the shared master's layout (sys_log sits beside audio).
setlocal
if "%~2"=="" (
  echo usage: build_mixer_decode.bat ^<file.ogg^> ^<file.mp3^>
  exit /b 2
)
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS%" >nul 2>&1
if errorlevel 1 exit /b 1
cd /d "%~dp0.."
cl /nologo /W3 /O2 /std:c++17 /EHsc /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I. /I..\sys_log /Fo:tests\ /Fe:tests\test_mixer_decode.exe tests\test_mixer_decode.cpp mixer.cpp stb_vorbis.c linux\audio_3d_null.cpp ..\sys_log\sys_log.cpp
if errorlevel 1 exit /b 1
tests\test_mixer_decode.exe "%~1" "%~2"
exit /b %ERRORLEVEL%
