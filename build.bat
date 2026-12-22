@echo off
rem Builds HP2Menu.asi (32-bit DLL) with the Visual Studio C++ x86 compiler.
rem No DirectX SDK is needed: src\d3d8min.h declares the few Direct3D 8 types the menu uses.
rem
rem Optional: set HP2_GAME_DIR to the game folder to copy the result into its scripts folder.
rem   set HP2_GAME_DIR=C:\Games\Need For Speed Hot Pursuit 2
rem   build.bat
setlocal

set "VS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
rem Prefer Visual Studio 2022 (the version the releases are built with), else the newest one installed.
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -version [17.0^,18.0^) -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS set "VS=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
if not exist "%VS%\VC\Auxiliary\Build\vcvarsall.bat" goto novs
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1

cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /MP /O2 /MT /EHsc /std:c++17 /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS /Fobuild\ /Fdbuild\ /LD ^
   src\dllmain.cpp src\util.cpp src\renderer.cpp src\menu.cpp src\input.cpp src\game.cpp src\hooks.cpp src\features.cpp src\screenshot.cpp src\autopilot.cpp src\world.cpp src\snowcover.cpp src\bakedlight.cpp src\roadlight.cpp src\lightcheck.cpp src\carlamps.cpp src\copwreck.cpp src\spikes.cpp src\cinema.cpp src\replay.cpp src\physics.cpp src\audio.cpp src\overlay3d.cpp src\pad.cpp ^
   /link /OUT:build\HP2Menu.asi /IMPLIB:build\HP2Menu.lib user32.lib gdi32.lib
if errorlevel 1 exit /b 1

if not defined HP2_GAME_DIR exit /b 0
tasklist /fi "imagename eq NFSHP2.exe" | find /i "NFSHP2.exe" >nul
if not errorlevel 1 goto running
if not exist "%HP2_GAME_DIR%\scripts" mkdir "%HP2_GAME_DIR%\scripts"
copy /y build\HP2Menu.asi "%HP2_GAME_DIR%\scripts\" >nul || exit /b 1
echo Installed to "%HP2_GAME_DIR%\scripts"
exit /b 0

:running
echo The game is running. Close NFSHP2.exe before installing the new HP2Menu.asi.
exit /b 1

:novs
echo Visual Studio with the C++ x86 build tools was not found.
echo Install Visual Studio 2019 or 2022 with "Desktop development with C++".
exit /b 1
