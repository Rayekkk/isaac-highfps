@echo off
rem Assembles the download: release\isaac-highfps-<ver>.zip
rem The Workshop item lives in workshop\; copy it to the game's mods\highfps_mcm_limit to upload.
setlocal
cd /d "%~dp0"
set VER=
for /f tokens^=2^ delims^=^" %%v in ('findstr /c:"define HIGHFPS_VERSION " src\version.h') do set VER=%%v
if not defined VER (echo could not read HIGHFPS_VERSION from src\version.h & exit /b 1)

rem The Workshop item's update notice compares the installed DLL with LATEST_DLL ("." stands
rem for the quotes, which findstr cannot take inside /c:).
findstr /r /c:"local LATEST_DLL = .%VER%." workshop\main.lua >nul || (
    echo workshop\main.lua: LATEST_DLL is not %VER%. Bump it, and upload the Workshop item after the release.
    exit /b 1
)

call "%~dp0build.bat" || exit /b 1

if exist release rmdir /s /q release
mkdir release\isaac-highfps\alternative-name

copy /y build\winmm.dll    release\isaac-highfps\ >nul
copy /y build\dbghelp.dll  release\isaac-highfps\alternative-name\ >nul
copy /y README.md          release\isaac-highfps\ >nul
copy /y LICENSE            release\isaac-highfps\LICENSE.txt >nul

rem tar, not Compress-Archive: Windows PowerShell 5.1 writes backslashes into zip paths, which
rem unzip on Linux and the Steam Deck takes for part of the file name.
tar -a -cf release\isaac-highfps-%VER%.zip -C release\isaac-highfps winmm.dll alternative-name README.md LICENSE.txt
if errorlevel 1 (echo ZIP_FAILED & exit /b 1)

echo.
echo   release\isaac-highfps-%VER%.zip   ^<- upload this to GitHub Releases
exit /b 0
