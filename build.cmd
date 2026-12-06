@echo off
rem ---------------------------------------------------------------------------
rem  Dopplers GPU Mon - one-click build.
rem  Needs a MinGW-w64 g++ and windres. If they are not on PATH (and not in
rem  %W64DEVKIT%\bin), w64devkit is downloaded to %TEMP% (about 70 MB, SHA-256
rem  verified, nothing is installed system-wide) and used for the build.
rem  Result: build\DopplersGpuMon.exe        Pass "nopause" to skip the final pause.
rem ---------------------------------------------------------------------------
setlocal
cd /d "%~dp0"
title Dopplers GPU Mon - build

set "W64_VER=2.12.0"
set "W64_FILE=w64devkit-x64-%W64_VER%.7z.exe"
set "W64_URL=https://github.com/skeeto/w64devkit/releases/download/v%W64_VER%/%W64_FILE%"
set "W64_SHA256=1d4842404cc394b15e49978707e8995c8ba29da366bcd2c34561381ddd556d5e"
set "TOOLS=%TEMP%\DopplersGpuMon-tools"

echo.
echo [1/3] Looking for a C++ compiler...
call :find_compiler
if defined HAVE_GCC goto compile

echo       No g++ / windres found.
echo       Downloading w64devkit %W64_VER% ^(about 70 MB^) from GitHub to
echo       %TOOLS%
if not exist "%TOOLS%" mkdir "%TOOLS%"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ProgressPreference='SilentlyContinue'; [Net.ServicePointManager]::SecurityProtocol=[Net.SecurityProtocolType]::Tls12; Invoke-WebRequest -UseBasicParsing -Uri '%W64_URL%' -OutFile '%TOOLS%\%W64_FILE%'"
if errorlevel 1 goto fail_download
echo       Verifying SHA-256...
powershell -NoProfile -ExecutionPolicy Bypass -Command "if ((Get-FileHash -Algorithm SHA256 -LiteralPath '%TOOLS%\%W64_FILE%').Hash -ne '%W64_SHA256%') { exit 1 }"
if errorlevel 1 goto fail_hash
echo       Unpacking...
"%TOOLS%\%W64_FILE%" -o"%TOOLS%" -y >nul
del "%TOOLS%\%W64_FILE%" >nul 2>nul
call :find_compiler
if not defined HAVE_GCC goto fail_unpack

:compile
echo [2/3] Compiling...
if not exist build mkdir build
pushd build
windres -O coff -i ..\src\gpumon.rc -o gpumon.res.o
if errorlevel 1 ( popd & goto fail_build )
popd
g++ -std=c++17 -O2 -DNDEBUG -mwindows -municode -static src\gui.cpp build\gpumon.res.o -o build\DopplersGpuMon.exe -lpdh -lgdi32 -luser32 -lcomdlg32 -ldwmapi -ldxgi -lshell32 -lole32 -luuid
if errorlevel 1 goto fail_build

echo [3/3] Done.
echo.
echo       %~dp0build\DopplersGpuMon.exe
echo.
goto end

:find_compiler
set "HAVE_GCC="
where g++ >nul 2>nul && where windres >nul 2>nul && set "HAVE_GCC=1"
if defined HAVE_GCC exit /b 0
if defined W64DEVKIT if exist "%W64DEVKIT%\bin\g++.exe" if exist "%W64DEVKIT%\bin\windres.exe" ( set "PATH=%W64DEVKIT%\bin;%PATH%" & set "HAVE_GCC=1" & exit /b 0 )
if exist "%TOOLS%\w64devkit\bin\g++.exe" ( set "PATH=%TOOLS%\w64devkit\bin;%PATH%" & set "HAVE_GCC=1" )
exit /b 0

:fail_download
echo.
echo  ERROR: download failed. Check your internet connection, or install any
echo  MinGW-w64 toolchain and put its bin folder on PATH ^(or set W64DEVKIT^).
goto end
:fail_hash
del "%TOOLS%\%W64_FILE%" >nul 2>nul
echo.
echo  ERROR: the downloaded file does not match the expected SHA-256. It was deleted.
goto end
:fail_unpack
echo.
echo  ERROR: could not unpack the toolchain into %TOOLS%
goto end
:fail_build
echo.
echo  ERROR: the build failed, see the messages above.
:end
if /i not "%~1"=="nopause" pause
endlocal
