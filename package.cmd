@echo off
rem Builds everything and produces dist\ModelPreviewSetup-<version>.exe (branded window)
rem and dist\ModelPreviewSetup-<version>-classic.exe (the plain installer inside it)
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\get-occt.ps1" || exit /b 1
call "%~dp0build.cmd" "%~dp0third_party\occt" || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\copy-deps.ps1" -Exe "%~dp0build\StepMesher.exe" -OcctBin "%~dp0third_party\occt\bin" || exit /b 1
set ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe
if not exist "%ISCC%" set ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe
if not exist "%ISCC%" (
  echo Inno Setup 6 not found. Install it with: winget install JRSoftware.InnoSetup
  exit /b 1
)
"%ISCC%" /Q "%~dp0installer\ModelPreview.iss" || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\wrap-installer.ps1" || exit /b 1
echo.
dir /b "%~dp0dist\*.exe"
