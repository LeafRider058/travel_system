@echo off
rem ============================================================================
rem  run.bat - one-click launcher for the travel_system desktop app (Windows)
rem
rem  Usage:
rem    double-click run.bat              open the module selector
rem    run.bat route                     member A: road-network navigation
rem    run.bat memberb                   member B: recommendation / query / nearby / users
rem    run.bat diary                     member C: travel diary community
rem    run.bat --module=memberb --demo --shot-dir shots
rem
rem  What it does:
rem    1. If build\bin\travel_system.exe is missing, it configures and builds
rem       the project with CMake (Release) and then launches it.
rem    2. The build copies the Qt runtime and the MinGW runtime next to the
rem       executable, so no PATH setup and no system-wide Qt install is needed.
rem    3. It runs from this folder, so relative paths such as data\ resolve.
rem
rem  No environment variables are modified permanently; no admin rights needed.
rem  NOTE: this file is intentionally ASCII-only. Chinese text in a .bat file
rem        breaks cmd.exe parsing under some code pages.
rem ============================================================================
setlocal EnableExtensions
cd /d "%~dp0"

set "EXE=build\bin\travel_system.exe"

rem ------------------------------------------- 1. build automatically if needed
if not exist "%EXE%" (
    echo [run] %EXE% not found, building with CMake...
    call :build
    if errorlevel 1 (
        echo.
        echo [run] Build failed. See README.md section 6.2 for the manual steps.
        pause
        exit /b 1
    )
)

rem ----------------------------- 2. fallback: add Qt to PATH if DLLs are missing
if not exist "build\bin\Qt6Core.dll" call :add_qt_path

rem ---------------------------------------------------------------- 3. launch
if "%~1"=="" (
    echo [run] starting %EXE% ...
    start "" "%EXE%"
    endlocal & exit /b 0
)
echo [run] starting %EXE% %*
echo.
"%EXE%" %*
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
    echo.
    echo [run] program exited with code %RC%
    pause
)
endlocal & exit /b %RC%
goto :eof


rem ============================================================================
rem  :add_qt_path - prepend a Qt bin directory to PATH (fallback only)
rem ============================================================================
:add_qt_path
if defined QTDIR (
    if exist "%QTDIR%\bin\Qt6Core.dll" (
        set "PATH=%QTDIR%\bin;%PATH%"
        echo [run] Qt runtime added from QTDIR: %QTDIR%\bin
        goto :eof
    )
)
for %%D in (
    "D:\Qt\6.11.1\mingw_64" "E:\Qt\6.11.1\mingw_64" "C:\Qt\6.11.1\mingw_64"
    "D:\Qt\6.8.3\mingw_64" "E:\Qt\6.8.3\mingw_64" "C:\Qt\6.8.3\mingw_64"
    "D:\Qt\6.5.0\mingw_64" "E:\Qt\6.5.0\mingw_64" "C:\Qt\6.5.0\mingw_64"
) do (
    if exist "%%~D\bin\Qt6Core.dll" (
        set "PATH=%%~D\bin;%PATH%"
        echo [run] Qt runtime added: %%~D\bin
        goto :eof
    )
)
echo [run] WARNING: no Qt 6 runtime found, the GUI may fail to start.
echo [run]          Set QTDIR to your Qt mingw_64 folder and retry.
goto :eof


rem ============================================================================
rem  :build - locate cmake / ninja / g++ and run one Release build
rem ============================================================================
:build
set "CMAKE_EXE="
set "NINJA_EXE="
set "MINGW_BIN="
set "QT_ROOT="

where cmake >nul 2>&1
if not errorlevel 1 set "CMAKE_EXE=cmake"
if not defined CMAKE_EXE if exist "E:\Qt\Tools\CMake_64\bin\cmake.exe" set "CMAKE_EXE=E:\Qt\Tools\CMake_64\bin\cmake.exe"
if not defined CMAKE_EXE if exist "D:\Qt\Tools\CMake_64\bin\cmake.exe" set "CMAKE_EXE=D:\Qt\Tools\CMake_64\bin\cmake.exe"
if not defined CMAKE_EXE if exist "C:\Program Files\CMake\bin\cmake.exe" set "CMAKE_EXE=C:\Program Files\CMake\bin\cmake.exe"
if not defined CMAKE_EXE if exist "C:\Program Files (x86)\CMake\bin\cmake.exe" set "CMAKE_EXE=C:\Program Files (x86)\CMake\bin\cmake.exe"

where ninja >nul 2>&1
if not errorlevel 1 set "NINJA_EXE=ninja"
if not defined NINJA_EXE if exist "E:\Qt\Tools\Ninja\ninja.exe" set "NINJA_EXE=E:\Qt\Tools\Ninja\ninja.exe"
if not defined NINJA_EXE if exist "D:\Qt\Tools\Ninja\ninja.exe" set "NINJA_EXE=D:\Qt\Tools\Ninja\ninja.exe"
if not defined NINJA_EXE if exist "C:\Qt\Tools\Ninja\ninja.exe" set "NINJA_EXE=C:\Qt\Tools\Ninja\ninja.exe"

if exist "E:\Qt\Tools\mingw1310_64\bin\g++.exe" set "MINGW_BIN=E:\Qt\Tools\mingw1310_64\bin"
if not defined MINGW_BIN if exist "D:\Qt\Tools\mingw1310_64\bin\g++.exe" set "MINGW_BIN=D:\Qt\Tools\mingw1310_64\bin"
if not defined MINGW_BIN if exist "D:\Qt\Tools\mingw1120_64\bin\g++.exe" set "MINGW_BIN=D:\Qt\Tools\mingw1120_64\bin"
if not defined MINGW_BIN if exist "D:\mingw64\bin\g++.exe" set "MINGW_BIN=D:\mingw64\bin"
if not defined MINGW_BIN if exist "C:\mingw64\bin\g++.exe" set "MINGW_BIN=C:\mingw64\bin"
if not defined MINGW_BIN if exist "C:\msys64\mingw64\bin\g++.exe" set "MINGW_BIN=C:\msys64\mingw64\bin"
if not defined MINGW_BIN (
    where g++ >nul 2>&1
    if not errorlevel 1 set "MINGW_BIN=."
)

if exist "E:\Qt\6.8.3\mingw_64\lib\cmake\Qt6" set "QT_ROOT=E:\Qt\6.8.3\mingw_64"
if not defined QT_ROOT if exist "D:\Qt\6.11.1\mingw_64\lib\cmake\Qt6" set "QT_ROOT=D:\Qt\6.11.1\mingw_64"
if not defined QT_ROOT if exist "E:\Qt\6.11.1\mingw_64\lib\cmake\Qt6" set "QT_ROOT=E:\Qt\6.11.1\mingw_64"
if not defined QT_ROOT if exist "C:\Qt\6.11.1\mingw_64\lib\cmake\Qt6" set "QT_ROOT=C:\Qt\6.11.1\mingw_64"
if not defined QT_ROOT if exist "D:\Qt\6.8.3\mingw_64\lib\cmake\Qt6" set "QT_ROOT=D:\Qt\6.8.3\mingw_64"
if not defined QT_ROOT if exist "C:\Qt\6.8.3\mingw_64\lib\cmake\Qt6" set "QT_ROOT=C:\Qt\6.8.3\mingw_64"
if not defined QT_ROOT if exist "D:\Qt\6.5.0\mingw_64\lib\cmake\Qt6" set "QT_ROOT=D:\Qt\6.5.0\mingw_64"
if not defined QT_ROOT if exist "C:\Qt\6.5.0\mingw_64\lib\cmake\Qt6" set "QT_ROOT=C:\Qt\6.5.0\mingw_64"
if not defined QT_ROOT if defined QTDIR if exist "%QTDIR%\lib\cmake\Qt6" set "QT_ROOT=%QTDIR%"

if not defined CMAKE_EXE (
    echo [build] cmake not found. Install CMake or add it to PATH.
    exit /b 1
)
if defined MINGW_BIN set "PATH=%MINGW_BIN%;%PATH%"

set "GEN_ARGS="
if defined NINJA_EXE (
    set "GEN_ARGS=-G Ninja"
    rem cmake needs ninja on its own search path as well
    if not "%NINJA_EXE%"=="ninja" (
        for %%P in ("%NINJA_EXE%") do set "PATH=%%~dpP;%PATH%"
    )
)
set "QT_ARGS="
if defined QT_ROOT set "QT_ARGS=-DCMAKE_PREFIX_PATH=%QT_ROOT%"
set "CC_ARGS="
if defined MINGW_BIN if not "%MINGW_BIN%"=="." set "CC_ARGS=-DCMAKE_CXX_COMPILER=%MINGW_BIN%\g++.exe"

echo [build] cmake   = %CMAKE_EXE%
echo [build] ninja   = %NINJA_EXE%
echo [build] g++     = %MINGW_BIN%
echo [build] Qt root = %QT_ROOT%
echo.

"%CMAKE_EXE%" -S . -B build %GEN_ARGS% -DCMAKE_BUILD_TYPE=Release %QT_ARGS% %CC_ARGS%
if errorlevel 1 exit /b 1
"%CMAKE_EXE%" --build build
if errorlevel 1 exit /b 1
exit /b 0
