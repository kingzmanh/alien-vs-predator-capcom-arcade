@echo off
rem Alien vs. Predator - join an online game
cd /d "%~dp0"
if not exist roms\prog_code.bin call SETUP.bat
echo.
set /p ADDR=Host's address (for Radmin VPN the 26.x.x.x one):
set /p LOCAL=How many players on THIS PC, 1 or 2? [1]
if "%LOCAL%"=="" set LOCAL=1
start "" avsp.exe --join %ADDR% --local %LOCAL%
