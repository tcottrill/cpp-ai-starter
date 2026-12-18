@echo off
rem SPDX-License-Identifier: MIT
rem Builds and runs the texture module's tests with MSVC. The module's own files
rem are built with /W4 /WX; the modules beside it (png_loader, jpeg_loader,
rem webp_loader, zip_reader, vk_core) are built from their folders.
rem
rem   texture_tests      no GPU: decoding, files, zip entries, inventory
rem   texture.cpp        again with TEXTURE_NO_JPEG and TEXTURE_NO_WEBP (compile only)
rem   texture_vk_tests   headless Vulkan through vk_core (SKIP without a Vulkan 1.3 device),
rem                      then again with the validation layer (SKIP when it is not installed)
rem   texture_gl_tests   OpenGL 4.5 on a hidden window (SKIP when the driver has none)
rem   glgen --check      the committed OpenGL loader of the test against a fresh one
rem                      (SKIP without Python)
rem
rem Usage: build_and_run.bat [c++17|c++20]
setlocal
set "STD=c++17"
if not "%~1"=="" set "STD=%~1"

where cl >nul 2>nul && goto :vsready
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT="
set "VSOUT=%TEMP%\texture_vsroot_%RANDOM%.txt"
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
for %%d in (build build\dep build\vkdep build\gldep build\cpu build\vk build\gl build\nodec) do if not exist %%d mkdir %%d

set "R=..\.."
set "VKC=%R%\vk_core"
set "INC=/I.. /I%R%\png_loader /I%R%\jpeg_loader /I%R%\webp_loader /I%R%\zip_reader /I%R%\sys_log"
set "VKINC=/I%VKC% /I%VKC%\third_party /I%R%\window"
set "MOD=cl /nologo /std:%STD% /W4 /WX /EHsc /O2 /utf-8 /DNOMINMAX"
set "DEP=cl /nologo /std:%STD% /W3 /EHsc /O2 /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /c"
set "RC=0"

echo === building the modules beside this one
%DEP% %INC% %R%\png_loader\png_loader.cpp %R%\jpeg_loader\jpeg_loader.cpp %R%\webp_loader\webp_loader.cpp %R%\zip_reader\zip_reader.cpp /Fobuild\dep\ >build\dep.log
if errorlevel 1 (
    type build\dep.log
    exit /b 1
)
%DEP% %VKINC% %VKC%\vk_loader.cpp %VKC%\vk_device.cpp %VKC%\vk_swapchain.cpp %VKC%\vk_frame.cpp %VKC%\vk_screen_pass.cpp %VKC%\vk_memory.cpp %VKC%\vk_upload.cpp %VKC%\vk_texture.cpp %VKC%\vk_pipeline.cpp %VKC%\vk_frame_alloc.cpp %VKC%\vk_hdr.cpp /Fobuild\vkdep\ >build\vkdep.log
if errorlevel 1 (
    type build\vkdep.log
    exit /b 1
)
cl /nologo /W3 /O2 /c gl\aae_gl.c gl\aae_wgl.c /Fobuild\gldep\ >build\gldep.log
if errorlevel 1 (
    type build\gldep.log
    exit /b 1
)

echo === texture_tests
%MOD% %INC% texture_tests.cpp ..\texture.cpp build\dep\*.obj /Fobuild\cpu\ /Fe:build\texture_tests.exe >build\texture_tests.log
if errorlevel 1 (
    type build\texture_tests.log
    set "RC=1"
    goto :nodec
)
build\texture_tests.exe %R%\jpeg_loader\tests\data %R%\webp_loader\tests\data
if errorlevel 1 set "RC=1"

:nodec
echo === texture.cpp without the JPEG and WebP decoders
%MOD% %INC% /DTEXTURE_NO_JPEG /DTEXTURE_NO_WEBP /c ..\texture.cpp /Fobuild\nodec\ >build\nodec.log
if errorlevel 1 (
    type build\nodec.log
    set "RC=1"
) else (
    echo compiles
)

echo === texture_vk_tests
%MOD% %INC% %VKINC% texture_vk_tests.cpp ..\texture.cpp ..\texture_vk.cpp build\dep\*.obj build\vkdep\*.obj /Fobuild\vk\ /Fe:build\texture_vk_tests.exe >build\texture_vk_tests.log
if errorlevel 1 (
    type build\texture_vk_tests.log
    set "RC=1"
    goto :gl
)
build\texture_vk_tests.exe
if errorlevel 1 set "RC=1"
echo === texture_vk_tests with the validation layer
build\texture_vk_tests.exe --validation
if errorlevel 78 set "RC=1"
if not errorlevel 77 if errorlevel 1 set "RC=1"

:gl
echo === texture_gl_tests
%MOD% %INC% /Igl texture_gl_tests.cpp ..\texture.cpp ..\texture_gl.cpp build\dep\*.obj build\gldep\*.obj /Fobuild\gl\ /Fe:build\texture_gl_tests.exe /link user32.lib gdi32.lib opengl32.lib >build\texture_gl_tests.log
if errorlevel 1 (
    type build\texture_gl_tests.log
    set "RC=1"
    goto :loader
)
build\texture_gl_tests.exe
if errorlevel 1 set "RC=1"

:loader
echo === glgen --check
where python >nul 2>nul
if errorlevel 1 (
    echo SKIP: Python not found
    goto :done
)
python %R%\glgen\glgen.py --config gl\glgen.json --check
if errorlevel 1 set "RC=1"

:done
if "%RC%"=="0" (echo ALL PASSED) else (echo FAILED)
endlocal & exit /b %RC%
