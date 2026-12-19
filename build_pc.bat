@echo off
setlocal EnableExtensions
title God Hand Recomp - Build PC
cd /d "%~dp0"

set "PRESET=release"
set "RECONFIG=0"
set "NO_PAUSE=0"

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="debug" (
    set "PRESET=debug"
) else if /i "%~1"=="release" (
    set "PRESET=release"
) else if /i "%~1"=="--reconfigure" (
    set "RECONFIG=1"
) else if /i "%~1"=="--no-pause" (
    set "NO_PAUSE=1"
) else if /i "%~1"=="-h" (
    goto :usage
) else if /i "%~1"=="--help" (
    goto :usage
)
shift
goto :parse_args

:usage
echo Usage: build_pc.bat [release^|debug] [--reconfigure] [--no-pause]
exit /b 0

:args_done
if defined CI set "NO_PAUSE=1"
set "OUT=%CD%\out\build\%PRESET%"

echo.
echo   ==========================================
echo     God Hand Recomp - PC Build (%PRESET%)
echo   ==========================================
echo.

echo [1/3] Locating Visual Studio toolchain...
set "VSDIR="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if not defined VSDIR if exist "D:\VisualStudioAPP\VisualStudio\Common7\Tools\VsDevCmd.bat" set "VSDIR=D:\VisualStudioAPP\VisualStudio"
if not defined VSDIR if defined VSINSTALLDIR if exist "%VSINSTALLDIR%\Common7\Tools\VsDevCmd.bat" set "VSDIR=%VSINSTALLDIR%"
if not defined VSDIR (
    echo [ERROR] Visual Studio with C++ x64 Build Tools not found.
    goto :fail
)

call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 -no_logo >nul
if errorlevel 1 (
    echo [ERROR] VsDevCmd.bat failed.
    goto :fail
)

set "VSCMAKE=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake"
if exist "%VSCMAKE%\CMake\bin" set "PATH=%VSCMAKE%\CMake\bin;%PATH%"
if exist "%VSCMAKE%\Ninja" set "PATH=%VSCMAKE%\Ninja;%PATH%"
if exist "%VSDIR%\VC\Tools\Llvm\x64\bin" set "PATH=%VSDIR%\VC\Tools\Llvm\x64\bin;%PATH%"
if exist "%ProgramFiles%\LLVM\bin\clang++.exe" set "PATH=%ProgramFiles%\LLVM\bin;%PATH%"

where cmake >nul 2>nul || (echo [ERROR] cmake not found in PATH. & goto :fail)
where ninja >nul 2>nul || (echo [ERROR] ninja not found in PATH. & goto :fail)
where clang++ >nul 2>nul || (echo [ERROR] clang++ not found in PATH. & goto :fail)

for /f "tokens=*" %%v in ('clang++ --version ^| findstr /i version') do echo       %%v

if "%RECONFIG%"=="1" goto :do_config
if not exist "%OUT%\build.ninja" goto :do_config
echo [2/3] Configure skipped (existing "%OUT%\build.ninja"; pass --reconfigure to re-run)
goto :do_build

:do_config
echo [2/3] Configuring CMake preset "%PRESET%"...
cmake --preset %PRESET%
if errorlevel 1 goto :fail

:do_build
echo [3/3] Building PC target ("%OUT%")...
cmake --build "%OUT%" --parallel
if errorlevel 1 goto :fail

set "EXE=%OUT%\GodHand.exe"
echo.
echo   Build succeeded:
echo   %EXE%
if exist "%EXE%" (
    for %%F in ("%EXE%") do echo   Size: %%~zF bytes
)
echo.

if "%NO_PAUSE%"=="1" exit /b 0
choice /c YN /n /m "  Launch GodHand.exe now? [Y/N] "
if not errorlevel 2 (
    start "" /d "%CD%" "%EXE%"
)
exit /b 0

:fail
echo.
echo   [FAILED] PC build did not complete.
if "%NO_PAUSE%"=="0" pause
exit /b 1
