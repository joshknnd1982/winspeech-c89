@echo off
rem Build the WinSpeech NVDA add-on: the engine DLL for 32-bit and 64-bit
rem NVDA, then the .nvda-addon package.
rem
rem Needs both MinGW-w64 toolchains. Defaults are the MSYS2 locations;
rem override them before running, for example:
rem   set MINGW32=C:\winlibs32\mingw32\bin
rem   set MINGW64=C:\winlibs64\mingw64\bin
setlocal
cd /d "%~dp0"
if not defined MINGW32 set MINGW32=C:\msys64\mingw32\bin
if not defined MINGW64 set MINGW64=C:\msys64\mingw64\bin
set ADDON=addon
set DRV=%ADDON%\synthDrivers\winspeech
set SRC=dll\wspdll.c ..\src\wsp_d01.c ..\src\wsp_d02.c ..\src\wsp_d03.c ..\src\wsp_d04.c ..\src\wsp_d05.c ..\src\wsp_d06.c ..\src\wsp_d07.c ..\src\wsp_d08.c ..\src\wsp_d09.c ..\src\wsp_d10.c ..\src\wsp_d11.c ..\src\wsp_d12.c ..\src\wsp_data.c ..\src\wsp_engine.c ..\src\wsp_lts.c ..\src\wsp_text.c 
set FLAGS=-std=c89 -O2 -Wall -I..\include -I..\src -shared -static -static-libgcc -s

if not exist "%MINGW32%\gcc.exe" (echo 32-bit gcc not found in %MINGW32% - set MINGW32. & goto :fail)
if not exist "%MINGW64%\gcc.exe" (echo 64-bit gcc not found in %MINGW64% - set MINGW64. & goto :fail)

if not exist "%DRV%\lib\x86" mkdir "%DRV%\lib\x86"
if not exist "%DRV%\lib\x64" mkdir "%DRV%\lib\x64"

echo Building 32-bit engine...
set "PATH=%MINGW32%;%PATH%"
"%MINGW32%\gcc.exe" %FLAGS% -o "%DRV%\lib\x86\winspeech.dll" %SRC% || goto :fail

echo Building 64-bit engine...
set "PATH=%MINGW64%;%PATH%"
"%MINGW64%\gcc.exe" %FLAGS% -o "%DRV%\lib\x64\winspeech.dll" %SRC% || goto :fail

echo Packaging...
for /f "tokens=2 delims== " %%v in ('findstr /b "version" "%ADDON%\manifest.ini"') do set VERSION=%%v
set OUT=winspeech-%VERSION%.nvda-addon
if exist "%OUT%" del "%OUT%"
if exist pkg.zip del pkg.zip
where tar >nul 2>nul || (echo tar.exe not found [Windows 10 1803 or later has it]. & goto :fail)
rem bsdtar writes a standard zip with forward-slash paths
tar -a -c -f pkg.zip -C "%ADDON%" manifest.ini synthDrivers doc || goto :fail
ren pkg.zip "%OUT%" || goto :fail
echo Built %OUT%
exit /b 0

:fail
echo Build failed.
exit /b 1
