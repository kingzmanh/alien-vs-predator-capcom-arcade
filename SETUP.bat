@echo off
rem Builds the game data (roms folder) from your own arcade ROM zips.
cd /d "%~dp0"
if not exist avsp.zip ( echo Put avsp.zip in this folder first. & pause & exit /b 1 )
if not exist qsound_hle.zip ( echo Put qsound_hle.zip in this folder first. & pause & exit /b 1 )
avsp.exe --import avsp.zip qsound_hle.zip roms
if errorlevel 1 pause
