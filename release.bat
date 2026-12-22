@echo off
rem Builds HP2Menu and packs the release ZIP:  release.bat 0.35  ->  release\HP2Menu-0.35.zip
rem The ZIP holds scripts\HP2Menu.asi, scripts\HP2Menu.ini (dist\, the shipped defaults), a read-me and the license.
setlocal
if "%~1"=="" (
    echo Usage: release.bat VERSION   for example: release.bat 0.35
    exit /b 1
)
cd /d "%~dp0"
findstr /c:"\"v%~1\"" src\menu.cpp >nul || (
    echo src\menu.cpp does not show version v%~1 in the menu footer. Update it first.
    exit /b 1
)

set "HP2_GAME_DIR="
call "%~dp0build.bat" || exit /b 1

set "STAGE=release\HP2Menu-%~1"
set "ZIP=release\HP2Menu-%~1.zip"
if exist "%STAGE%" rmdir /s /q "%STAGE%"
if exist "%ZIP%" del "%ZIP%"
mkdir "%STAGE%\scripts" || exit /b 1
copy /y build\HP2Menu.asi "%STAGE%\scripts\" >nul || exit /b 1
copy /y dist\HP2Menu.ini "%STAGE%\scripts\" >nul || exit /b 1
copy /y dist\README.txt "%STAGE%\HP2Menu - Read me.txt" >nul || exit /b 1
copy /y LICENSE "%STAGE%\HP2Menu - License.txt" >nul || exit /b 1

rem Windows' own tar writes ZIP files; the one of Git (in front in its shell) only pretends to
"%SystemRoot%\System32\tar.exe" -a -c -f "%ZIP%" -C "%STAGE%" scripts "HP2Menu - Read me.txt" "HP2Menu - License.txt" || exit /b 1
echo Created %ZIP%
powershell -NoProfile -Command "'SHA-256: ' + (Get-FileHash '%ZIP%' -Algorithm SHA256).Hash"
exit /b 0
