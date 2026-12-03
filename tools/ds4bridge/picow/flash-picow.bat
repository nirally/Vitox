@echo off
rem Vitox DS4 bridge: flash the Raspberry Pi Pico W and set up its Wi-Fi (runs flash-picow.ps1).
rem Extra options are passed through, for example:  flash-picow.bat -WifiOnly
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-picow.ps1" %*
echo.
pause
