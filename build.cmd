@echo off
rem Builds Release into .\build. Pass an OpenCascade root to also build StepMesher.exe:
rem   build.cmd C:\path\to\occt
setlocal
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VSROOT=%%i
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set OCCT=
if not "%~1"=="" set OCCT=-DOCCT_ROOT=%~1
cmake -S "%~dp0." -B "%~dp0build" -G Ninja -DCMAKE_BUILD_TYPE=Release %OCCT% || exit /b 1
cmake --build "%~dp0build" || exit /b 1
