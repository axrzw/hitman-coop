@echo off
setlocal
cd /d "%~dp0"
rem Checks every ZHMModSDK v4.2.1 pattern against YOUR HITMAN3.exe (read locally, never copied or sent).
set PY=
where py >nul 2>nul && set PY=py -3
if not defined PY where python >nul 2>nul && set PY=python
if not defined PY (echo Python 3 is needed. & pause & exit /b 1)
set GAME=%~1
if not defined GAME for /f "delims=" %%G in ('%PY% -I find_game.py') do set GAME=%%G
if not defined GAME (echo Drag the "HITMAN 3" folder onto this file. & pause & exit /b 1)
%PY% -m pip install --quiet pefile
if not exist sdk\ZHMModSDK-4.2.1 powershell -NoProfile -Command "Invoke-WebRequest https://github.com/OrfeasZ/ZHMModSDK/archive/refs/tags/v4.2.1.zip -OutFile sdk.zip; Expand-Archive sdk.zip -DestinationPath sdk -Force"
%PY% -I tools\check-sdk-patterns.py "%GAME%\Retail\HITMAN3.exe" sdk\ZHMModSDK-4.2.1 > sdk-check.txt 2>&1
type sdk-check.txt
echo.
echo Send sdk-check.txt back in the chat.
pause
