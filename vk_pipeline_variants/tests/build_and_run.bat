@echo off
rem SPDX-License-Identifier: MIT
rem Builds and runs the vk_pipeline_variants test with MSVC. It needs a Vulkan
rem 1.3 device (prints SKIP and passes without one), and builds the vk_core
rem sources from the folder beside this module.
rem Usage: build_and_run.bat [c++17|c++20]
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\vk_pipeline_variants_vsroot_%RANDOM%.txt"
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

rem vk_core's sources, its tests folder (microtest.h, smoke_shaders), the
rem window module (sys_window.h, included by vk_core.h) and sys_log.h.
set "VKC=..\..\vk_core"
set "INC=/I.. /I%VKC% /I%VKC%\third_party /I%VKC%\tests /I..\..\window /I..\..\sys_log"
set "SRC=%VKC%\vk_loader.cpp %VKC%\vk_device.cpp %VKC%\vk_swapchain.cpp %VKC%\vk_frame.cpp %VKC%\vk_screen_pass.cpp %VKC%\vk_memory.cpp %VKC%\vk_upload.cpp %VKC%\vk_texture.cpp %VKC%\vk_pipeline.cpp %VKC%\vk_frame_alloc.cpp %VKC%\vk_hdr.cpp"

cl /nologo /std:%STD% /W4 /EHsc /O2 /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS %INC% vk_pipeline_variants_tests.cpp %SRC% /Fobuild\ /Fe:build\vk_pipeline_variants_tests.exe
if errorlevel 1 exit /b 1

build\vk_pipeline_variants_tests.exe
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
