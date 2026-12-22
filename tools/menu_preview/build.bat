@echo off
rem Builds menu_preview.exe: draws all menu pages into pictures without the game running, and lists texts that do not fit.
rem   build.bat
rem   ..\..\build\menu_preview.exe "C:\Games\Need For Speed Hot Pursuit 2\NFSHP2.exe" out de
setlocal
set "VS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS set "VS=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
cd /d "%~dp0..\.."
if not exist build\preview mkdir build\preview
cl /nologo /MP /O2 /MT /EHsc /std:c++17 /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /Fobuild\preview\ /Fdbuild\preview\ ^
   tools\menu_preview\preview.cpp src\util.cpp src\renderer.cpp src\menu.cpp src\input.cpp src\game.cpp src\hooks.cpp src\screenshot.cpp src\autopilot.cpp src\world.cpp src\snowcover.cpp src\bakedlight.cpp src\roadlight.cpp src\lightcheck.cpp src\carlamps.cpp src\copwreck.cpp src\spikes.cpp src\cinema.cpp src\replay.cpp src\physics.cpp src\audio.cpp src\overlay3d.cpp src\pad.cpp ^
   /link /OUT:build\menu_preview.exe /BASE:0x20000000 /FIXED /DYNAMICBASE:NO user32.lib gdi32.lib
