@echo off
rem Builds hello_window.exe with MSVC from the modules in this repository.
rem Usage: build.bat [run or selftest]
rem   run       build, then start the program
rem   selftest  build, then run 30 frames and check the exit code (used by CI)
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere.exe not found & exit /b 1)
set "VSINSTALL="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (echo No Visual Studio with the C++ x64 tools was found & exit /b 1)
if "%VSCMD_ARG_TGT_ARCH%"=="" call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

cd /d "%~dp0"
if not exist build mkdir build
set "R=%~dp0..\.."

rem One line per module: its include folder, then the files it says to compile.
set "INC=/I"%R%\window" /I"%R%\monitor_select" /I"%R%\sys_log" /I"%R%\audio" /I"%R%\input" /I"%R%\stick_shape""
set "WINDOW="%R%\window\window_layout.cpp" "%R%\window\window_args.cpp" "%R%\window\win32\*.cpp" "%R%\monitor_select\monitor_select.cpp""
set "SYSLOG="%R%\sys_log\sys_log.cpp""
set "AUDIO="%R%\audio\mixer.cpp" "%R%\audio\voice_mixer.cpp" "%R%\audio\wav_writer.cpp" "%R%\audio\xaudio2_backend.cpp" "%R%\audio\wasapi_backend.cpp" "%R%\audio\audio_3d.cpp""
set "INPUT="%R%\input\Joystick.cpp" "%R%\input\joy_log.cpp" "%R%\input\joy_shape_pass.cpp" "%R%\input\device_class.cpp" "%R%\input\pad_db.cpp" "%R%\input\pad_map.cpp" "%R%\stick_shape\stick_shape.cpp""

rem AUDIO_NO_OGG / AUDIO_NO_MP3: WAV only, so the two decoders are not compiled in.
cl /nologo /EHsc /std:c++17 /W3 /MD /O2 /DNOMINMAX /DUNICODE /D_UNICODE /DAUDIO_NO_OGG /DAUDIO_NO_MP3 %INC% /Fo:build\ ^
   hello_window.cpp %WINDOW% %SYSLOG% %AUDIO% %INPUT% ^
   /Fe:build\hello_window.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib shcore.lib dwmapi.lib dxgi.lib >build\build.log
if errorlevel 1 (type build\build.log & echo BUILD FAILED & exit /b 1)
echo Built build\hello_window.exe

if /i "%~1"=="run" start "" build\hello_window.exe
if /i "%~1"=="selftest" (
    build\hello_window.exe -selftest
    if errorlevel 1 (echo SELFTEST FAILED & type hello_window.log & exit /b 1)
    echo Selftest passed.
)
exit /b 0
