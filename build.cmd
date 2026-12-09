@echo off
rem Builds Release into .\build. Pass an OpenCascade root to also build StepMesher.exe:
rem   build.cmd C:\path\to\occt
setlocal
rem The command starts with "call" so cmd keeps the quotes around a path containing "(x86)".
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT (
  echo Visual Studio Build Tools with the C++ workload not found.
  exit /b 1
)
rem vcvars64.bat itself looks for vswhere.exe on the PATH.
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set OCCT=
if not "%~1"=="" set OCCT=-DOCCT_ROOT=%~1
cmake -S "%~dp0." -B "%~dp0build" -G Ninja -DCMAKE_BUILD_TYPE=Release %OCCT% || exit /b 1
cmake --build "%~dp0build" || exit /b 1
