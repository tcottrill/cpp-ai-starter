@echo off
setlocal
rem Regenerates AAE's four loader files with the shared glgen into a temp folder and compares them
rem byte for byte with the files committed in the AAE repo. Writes nothing into the repo.
rem Usage: check_aae.bat <path to AAE repo>   (or set AAE_REPO)

set "REPO=%~1"
if "%REPO%"=="" set "REPO=%AAE_REPO%"
if "%REPO%"=="" (echo Usage: check_aae.bat ^<path to AAE repo^> & exit /b 2)
set "HERE=%~dp0"
set "GLGEN=%HERE%..\glgen.py"
set "EXAMPLE=%HERE%..\examples\aae\glgen.json"

set "PY="
where python >nul 2>nul && set "PY=python"
if not defined PY (where py >nul 2>nul && set "PY=py -3")
if not defined PY (echo FAIL: neither python nor py found on PATH & exit /b 2)

if not exist "%REPO%\aae\system\graphics" (echo FAIL: %REPO% does not look like the AAE repo & exit /b 2)

set "TMP_DIR=%TEMP%\glgen_check_%RANDOM%%RANDOM%"
mkdir "%TMP_DIR%\out" || exit /b 2

rem Temp config: the example with "root" pointed at the repo (forward slashes keep JSON valid).
set "REPO_FWD=%REPO:\=/%"
%PY% -c "import json,sys; c=json.load(open(sys.argv[1])); c['root']=sys.argv[2]; json.dump(c,open(sys.argv[3],'w'))" "%EXAMPLE%" "%REPO_FWD%" "%TMP_DIR%\glgen.json"
if errorlevel 1 (echo FAIL: could not build temp config & exit /b 2)

%PY% "%GLGEN%" --config "%TMP_DIR%\glgen.json" --out-dir "%TMP_DIR%\out"
if errorlevel 1 (echo FAIL: glgen.py returned an error & rmdir /s /q "%TMP_DIR%" & exit /b 1)

set "FAILED=0"
for %%F in (aae_gl.h aae_gl.c aae_wgl.h aae_wgl.c) do (
    fc /b "%TMP_DIR%\out\%%F" "%REPO%\aae\system\graphics\%%F" >nul 2>nul
    if errorlevel 1 (
        echo FAIL: %%F differs from the repo copy
        set "FAILED=1"
    ) else (
        echo PASS: %%F identical
    )
)

rmdir /s /q "%TMP_DIR%"
if "%FAILED%"=="1" exit /b 1
echo All four files identical.
exit /b 0
