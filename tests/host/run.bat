@echo off
REM Compile et lance les tests host sous MSVC. Aucun materiel, aucun ESP-IDF.
REM Les sources du firmware sont compilees directement avec les stubs de
REM tests/host/stubs : ce qui est teste est le vrai code, pas une copie.
setlocal enabledelayedexpansion
set RACINE=%~dp0
set RACINE=%RACINE:~0,-1%

set VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat
if not exist "%VCVARS%" (
    echo vcvars64.bat introuvable : lancer depuis un x64 Native Tools Prompt.
    exit /b 1
)
call "%VCVARS%" >nul 2>&1

REM vcvars change le repertoire courant : tous les chemins sont absolus.
set P=%RACINE:\=/%

set SRC=%P%/main/test_main.c %P%/main/test_decide.c %P%/main/test_json.c %P%/main/test_embed.c
set SRC=%SRC% %P%/stubs/adc_stub.c %P%/stubs/cjson_stub.c %P%/stubs/esp_err_stub.c
set SRC=%SRC% %P%/stubs/nvs_stub.c %P%/stubs/mbedtls/md_stub.c
set SRC=%SRC% %P%/../../components/arrosage_common/json.c %P%/../../components/arrosage_common/embed.c
set SRC=%SRC% %P%/../../components/arrosage_config/config.c
set SRC=%SRC% %P%/../../components/arrosage_auth/auth.c
set SRC=%SRC% %P%/../../components/arrosage_sensor/sensor.c
set SRC=%SRC% %P%/../../components/arrosage_prov/prov_validation.c
set SRC=%SRC% %P%/../../master/main/maj_version.c
set SRC=%SRC% %P%/../../master/main/decide.c
set SRC=%SRC% %P%/../../master/main/jeton.c

set OUT=%P%/build_msvc
if not exist "%OUT%" mkdir "%OUT%"

if not exist "%OUT%" mkdir "%OUT%"

set INC=/I %P% /I %P%/stubs
set INC=%INC% /I %P%/../../components/arrosage_common/include
set INC=%INC% /I %P%/../../components/arrosage_config/include
set INC=%INC% /I %P%/../../components/arrosage_auth/include
set INC=%INC% /I %P%/../../components/arrosage_sensor/include
set INC=%INC% /I %P%/../../components/arrosage_prov/include
set INC=%INC% /I %P%/../../master/main

REM /Fe et /Fo en absolu : vcvars a change le repertoire courant, un chemin
REM relatif deposerait l'executable hors du dossier attendu.
pushd "%OUT%"
cl /nologo /W3 /Fe:"%OUT%\tests.exe" /Fo:"%OUT%\\" %SRC% %INC%
if errorlevel 1 (
    echo.
    echo COMPILATION ECHOUEE
    popd
    exit /b 1
)
popd

"%OUT%\tests.exe"
set RC=%ERRORLEVEL%
echo TESTS_EXITCODE=%RC%
exit /b %RC%
