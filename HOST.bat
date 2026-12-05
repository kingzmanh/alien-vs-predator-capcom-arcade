@echo off
rem Alien vs. Predator - host an online game (LAN, Radmin VPN, or internet with UDP port 7845 forwarded)
cd /d "%~dp0"
if not exist roms\prog_code.bin call SETUP.bat
echo.
echo Your addresses (give the right one to your friends):
ipconfig | findstr /c:"IPv4"
echo.
echo Radmin VPN addresses start with 26.  On a home network they usually start with 192.168.
echo.
set /p TOTAL=How many players in total, 2 or 3?
set /p LOCAL=How many of them play on THIS PC, 1, 2 or 3? [1]
if "%LOCAL%"=="" set LOCAL=1
start "" avsp.exe --host %TOTAL% --local %LOCAL%
