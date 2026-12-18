@echo off
setlocal

rem Soul Collector build script. Paths can be overridden from the environment:
rem   VCPKG_ROOT            vcpkg checkout             (default D:\vcpkg)
rem   COMMONLIB_SSE_FOLDER  CommonLibSSE-NG checkout   (default ..\donors\CommonLibSSE-NG-alandtse)
rem   SC_DEPLOY_DIR         SE SKSE\Plugins target     ("none" disables)
rem   SC_DEPLOY_DIR_AE      AE SKSE\Plugins target     ("none" disables)
rem   MSVC_TOOLSET          -T toolset spec            (default version=14.44)
rem Usage: build.bat [clean]

set "SRC_DIR=%~dp0"
if "%SRC_DIR:~-1%"=="\" set "SRC_DIR=%SRC_DIR:~0,-1%"
set "BUILD_DIR=%SRC_DIR%\build"

if not defined VCPKG_ROOT set "VCPKG_ROOT=D:\vcpkg"
if not defined COMMONLIB_SSE_FOLDER set "COMMONLIB_SSE_FOLDER=%SRC_DIR%\..\donors\CommonLibSSE-NG-alandtse"
if not defined SC_DEPLOY_DIR set "SC_DEPLOY_DIR=X:\LastriumApp\legacy-build-9\modpack\mods\test\SKSE\Plugins"
if /I "%SC_DEPLOY_DIR%"=="none" set "SC_DEPLOY_DIR="
if not defined SC_DEPLOY_DIR_AE set "SC_DEPLOY_DIR_AE=X:\LastriumApp\SKYRIM AEGIS\MO2\mods\SoulCollector\SKSE\Plugins"
if /I "%SC_DEPLOY_DIR_AE%"=="none" set "SC_DEPLOY_DIR_AE="
if not defined MSVC_TOOLSET set "MSVC_TOOLSET=version=14.44"

if /I "%1"=="clean" (
    if exist "%BUILD_DIR%" rd /s /q "%BUILD_DIR%"
)
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

echo === Configuring SoulCollector ===
cmake -B "%BUILD_DIR%" -S "%SRC_DIR%" ^
    -G "Visual Studio 17 2022" -A x64 -T %MSVC_TOOLSET% ^
    -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" ^
    -DVCPKG_TARGET_TRIPLET="x64-windows-static" ^
    -DVCPKG_MANIFEST_MODE=OFF ^
    -DCMAKE_PREFIX_PATH="%VCPKG_ROOT%\installed\x64-windows-static" ^
    -DCOMMONLIB_SSE_FOLDER="%COMMONLIB_SSE_FOLDER%" ^
    -DSC_DEPLOY_DIR="%SC_DEPLOY_DIR%" ^
    -DSC_DEPLOY_DIR_AE="%SC_DEPLOY_DIR_AE%"
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] CMake configuration failed.
    exit /b %ERRORLEVEL%
)

echo === Building SoulCollector (Release) ===
cmake --build "%BUILD_DIR%" --config Release -- /m
if %ERRORLEVEL% EQU 0 (
    echo [SUCCESS] SoulCollector compiled.
) else (
    echo [ERROR] Build failed.
    exit /b %ERRORLEVEL%
)
