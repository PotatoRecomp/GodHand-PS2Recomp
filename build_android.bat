@echo off
setlocal EnableExtensions
title God Hand Recomp - Build Android APK
cd /d "%~dp0"

set "RELEASE_TAG="
set "PGO_MODE="
set "NO_PAUSE=0"

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="--no-pause" (
    set "NO_PAUSE=1"
) else if /i "%~1"=="-h" (
    goto :usage
) else if /i "%~1"=="--help" (
    goto :usage
) else if /i "%~1"=="USE" (
    set "PGO_MODE=USE"
) else if /i "%~1"=="OFF" (
    set "PGO_MODE=OFF"
) else if /i "%~1"=="GENERATE" (
    set "PGO_MODE=GENERATE"
) else if not defined RELEASE_TAG (
    set "RELEASE_TAG=%~1"
) else if not defined PGO_MODE (
    set "PGO_MODE=%~1"
)
shift
goto :parse_args

:usage
echo Usage: build_android.bat [releaseTag] [USE^|OFF^|GENERATE] [--no-pause]
echo Example: build_android.bat v8
echo          build_android.bat v8 USE --no-pause
exit /b 0

:args_done
if defined CI set "NO_PAUSE=1"

echo.
echo   ==========================================
echo     God Hand Recomp - Android Release APK
echo   ==========================================
echo.

if not defined RELEASE_TAG if "%NO_PAUSE%"=="0" (
    set /p "RELEASE_TAG=  Release tag for auto-updater [Enter = default in build.gradle]: "
)

echo [1/3] Checking JDK, Android SDK, and Gradle...

if not defined JAVA_HOME (
    for /d %%D in ("%ProgramFiles%\Eclipse Adoptium\jdk-21*" "%ProgramFiles%\Eclipse Adoptium\jdk-17*" "%ProgramFiles%\Java\jdk-21*" "%ProgramFiles%\Java\jdk-17*" "D:\DevTools\jdk-21*" "%ProgramFiles%\Android\Android Studio\jbr") do (
        if not defined JAVA_HOME if exist "%%~D\bin\java.exe" set "JAVA_HOME=%%~D"
    )
)
if not defined JAVA_HOME (
    echo [ERROR] JAVA_HOME not found. Install JDK 17/21 or set JAVA_HOME.
    goto :fail
)
if not exist "%JAVA_HOME%\bin\java.exe" (
    echo [ERROR] Invalid JAVA_HOME: "%JAVA_HOME%"
    goto :fail
)

if not defined ANDROID_HOME if defined ANDROID_SDK_ROOT set "ANDROID_HOME=%ANDROID_SDK_ROOT%"
if not defined ANDROID_HOME if exist "D:\DevTools\Android_Studio_Sdk\platform-tools\adb.exe" set "ANDROID_HOME=D:\DevTools\Android_Studio_Sdk"
if not defined ANDROID_HOME if exist "%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe" set "ANDROID_HOME=%LOCALAPPDATA%\Android\Sdk"
if not defined ANDROID_HOME (
    echo [ERROR] ANDROID_HOME not found. Set ANDROID_HOME to your Android SDK path.
    goto :fail
)

set "GRADLE_CMD="
if exist "%CD%\android\gradlew.bat" set "GRADLE_CMD=%CD%\android\gradlew.bat"
if not defined GRADLE_CMD if exist "D:\DevTools\gradle-8.14.3\bin\gradle.bat" set "GRADLE_CMD=D:\DevTools\gradle-8.14.3\bin\gradle.bat"
if not defined GRADLE_CMD (
    for /f "delims=" %%G in ('where gradle 2^>nul') do if not defined GRADLE_CMD set "GRADLE_CMD=%%G"
)
if not defined GRADLE_CMD (
    echo [ERROR] Gradle not found. Install Gradle 8.14+ or add gradle to PATH.
    goto :fail
)

echo       JAVA_HOME    = %JAVA_HOME%
echo       ANDROID_HOME = %ANDROID_HOME%
echo       GRADLE       = %GRADLE_CMD%

set "GRADLE_ARGS=--no-daemon"
if defined RELEASE_TAG (
    set "GRADLE_ARGS=%GRADLE_ARGS% -PreleaseTag=%RELEASE_TAG%"
    echo       RELEASE_TAG  = %RELEASE_TAG%
) else (
    echo       RELEASE_TAG  = ^(default from git tag / build.gradle^)
)
if defined PGO_MODE (
    set "GRADLE_ARGS=%GRADLE_ARGS% -PpgoMode=%PGO_MODE%"
    echo       PGO_MODE     = %PGO_MODE%
) else (
    echo       PGO_MODE     = ^(default: USE if out\pgo\godhand.profdata exists^)
)

echo.
echo [2/3] Building Android Release APK...
pushd "%CD%\android"
call "%GRADLE_CMD%" %GRADLE_ARGS% assembleRelease
set "RC=%ERRORLEVEL%"
popd
if not "%RC%"=="0" goto :fail

set "APK=%CD%\android\app\build\outputs\apk\release\app-release.apk"
if not exist "%APK%" (
    echo [ERROR] Expected APK not found: "%APK%"
    goto :fail
)

echo.
echo [3/3] Build summary
echo       APK: %APK%
for %%F in ("%APK%") do echo       Size: %%~zF bytes
for /f "skip=1 tokens=*" %%H in ('certutil -hashfile "%APK%" SHA256 ^| findstr /v /i "CertUtil"') do (
    echo       SHA256: %%H
    goto :hash_done
)
:hash_done

if defined RELEASE_TAG (
    set "TAGGED_APK=%CD%\android\app\build\outputs\apk\release\GodHand-%RELEASE_TAG%.apk"
    copy /y "%APK%" "%TAGGED_APK%" >nul
    echo       Release copy: %TAGGED_APK%
)
echo.

if "%NO_PAUSE%"=="1" exit /b 0

set "ADB=%ANDROID_HOME%\platform-tools\adb.exe"
if exist "%ADB%" (
    choice /c YN /n /m "  Install APK to connected ADB device? [Y/N] "
    if not errorlevel 2 (
        echo.
        "%ADB%" install -r "%APK%"
        pause
    )
) else (
    pause
)
exit /b 0

:fail
echo.
echo   [FAILED] Android build did not complete.
if "%NO_PAUSE%"=="0" pause
exit /b 1
