@echo off
rem Builds the game data (roms folder) from your own arcade ROM zips. Needs Python 3.
cd /d "%~dp0"
if not exist avsp.zip ( echo Put avsp.zip in this folder first. & pause & exit /b 1 )
if not exist qsound_hle.zip ( echo Put qsound_hle.zip in this folder first. & pause & exit /b 1 )
python tools\extract.py avsp.zip qsound_hle.zip roms
if errorlevel 1 pause
