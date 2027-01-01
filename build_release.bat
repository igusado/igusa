@echo off
setlocal
cd /d "%~dp0"
if not defined CMAKE_EXE set "CMAKE_EXE=cmake"
"%CMAKE_EXE%" --version >nul 2>nul
if errorlevel 1 (
    echo ERROR: could not run "%CMAKE_EXE%".
    echo Add cmake to PATH, or set CMAKE_EXE to the full path of cmake.exe.
    exit /b 1
)
if exist "build\igusa.sln" goto build
if defined QT_DIR (
    "%CMAKE_EXE%" -S . -B build "-DCMAKE_PREFIX_PATH=%QT_DIR%"
) else (
    "%CMAKE_EXE%" -S . -B build
)
if errorlevel 1 (
    echo ERROR: could not configure the build. If Qt was not found, set QT_DIR to the folder
    echo of Qt for your compiler, the one that contains bin and lib.
    exit /b 1
)
:build
"%CMAKE_EXE%" --build build --config Release
exit /b %errorlevel%
