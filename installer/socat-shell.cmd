@echo off
set "PATH=%~dp0;%PATH%"
echo Socat 1.8.1.3 with virtual COM support
echo.
echo Listen: socat.exe -d -d VCOM:MyPort1 TCP4-LISTEN:5000,bind=0.0.0.0,reuseaddr
echo.
echo See QUICKSTART.txt for examples.
