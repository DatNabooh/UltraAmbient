@echo off
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo [ERREUR] Visual Studio / Build Tools introuvable.
  exit /b 1
)
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
  echo [ERREUR] Outils C++ MSVC introuvables.
  exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1

if not exist build mkdir build
if not exist src\app.ico powershell -NoProfile -ExecutionPolicy Bypass -File tools\make_icon.ps1 || exit /b 1

rc /nologo /fo build\app.res src\app.rc || exit /b 1
cl /nologo /O2 /GL /MT /utf-8 /W3 /EHsc /permissive- /std:c++17 /DUNICODE /D_UNICODE ^
   /Fo:build\ src\main.cpp build\app.res /Fe:UltraAmbient.exe ^
   /link /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /MANIFEST:EMBED /MANIFESTINPUT:src\app.manifest || exit /b 1

echo.
echo OK : UltraAmbient.exe
