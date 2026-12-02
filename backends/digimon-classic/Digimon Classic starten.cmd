@echo off
setlocal
pushd "%~dp0" || exit /b 1
echo 1. Digital Monster Ver. 1 ^(1997^)
echo 2. Digital Monster Ver. 2 ^(1998^)
echo 3. Digital Monster Ver. 3 ^(1998^)
choice /c 123 /n /m "Version: "
set "model="
if "%errorlevel%"=="1" set "model=digimon"
if "%errorlevel%"=="2" set "model=digimonv2"
if "%errorlevel%"=="3" set "model=digimonv3"
if not defined model exit /b 2
"mame\mame.exe" -verifyroms %model% -rompath roms
if errorlevel 1 (
    echo Das ROM-Set %model% fehlt oder stimmt nicht mit MAME 0.289 ueberein.
    pause
    exit /b 1
)
echo A: Strg links   B: Alt links   C: Leertaste   Tastenbelegung: Tab
"mame\mame.exe" %model% -rompath roms -window -skip_gameinfo -autosave
exit /b %errorlevel%
