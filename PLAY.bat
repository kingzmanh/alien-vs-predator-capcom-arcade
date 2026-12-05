@echo off
rem Alien vs. Predator - PC native
cd /d "%~dp0"
if not exist roms\prog_code.bin call SETUP.bat
start "" avsp.exe
