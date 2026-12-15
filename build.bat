@echo off
setlocal
set "GAME_TITLE=God Hand - PS2 ELF Recomp"
set "GAME_ELF=SLUS_215.03"
set "GAME_EXE=GodHand"
title %GAME_TITLE% - Build
cd /d "%~dp0"
echo.
echo   %GAME_TITLE%
echo   ==================
echo.

set "PF86=%ProgramFiles(x86)%"
set "VSINST=%PF86%\Microsoft Visual Studio\Installer"
set "VSWHERE=%VSINST%\vswhere.exe"
set "PRESET=release"
if /i "%~1"=="debug" set "PRESET=debug"
set "OUT=%CD%\out\build\%PRESET%"

if not exist assets\*.iso goto :nogame
if not exist assets\%GAME_ELF% (
    for %%I in (assets\*.iso) do 7z e -oassets -aos "%%I" %GAME_ELF% || goto :fail
)
if not exist assets\%GAME_ELF% goto :nogame
certutil -hashfile "assets\%GAME_ELF%" SHA256 | findstr /ix "1742f95bef65bdb2aa57b7a77df4ac7619a092e9646e1ea325bc32ec8a64f3cd" >nul || (
    echo Unsupported God Hand ELF.
    goto :fail
)

echo [1/3] Toolchain
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto :fail
call :setuptools
if not defined TOOLS_OK goto :fail
for /f "tokens=*" %%v in ('clang++ --version ^| findstr /i version') do echo       %%v

echo [2/3] Configure
if not exist config\game.toml goto :fail
cmake --preset %PRESET% || goto :fail
echo [3/3] Game code
cmake --build "%OUT%" || goto :fail

echo.
echo   %GAME_TITLE% built.
echo   out\build\%PRESET%\%GAME_EXE%.exe
echo.
if defined CI exit /b 0
choice /c YN /n /m "  Play now? [Y/N] "
if not errorlevel 2 (start "" /d "%OUT%" "%OUT%\%GAME_EXE%.exe") else (pause)
exit /b 0

:setuptools
set TOOLS_OK=
set MISSING=
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 >nul
set "VSCMAKE=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%VSDIR%\VC\Tools\Llvm\x64\bin;%PATH%"
if exist "%ProgramFiles%\LLVM\bin\clang++.exe" set "PATH=%ProgramFiles%\LLVM\bin;%PATH%"
where clang++ >nul 2>nul || set MISSING=%MISSING% clang++
where cmake   >nul 2>nul || set MISSING=%MISSING% cmake
where ninja   >nul 2>nul || set MISSING=%MISSING% ninja
if defined MISSING exit /b 0
set TOOLS_OK=1
exit /b 0

:nogame
echo   Put the God Hand US ISO in assets and install 7-Zip or extract %GAME_ELF% beside it.
goto :fail

:fail
echo   Build failed.
if not defined CI pause
exit /b 1
