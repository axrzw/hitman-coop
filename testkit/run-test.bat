@echo off
setlocal
chcp 65001 >nul
cd /d "%~dp0"
echo ==============================================
echo   HITMAN Co-op - in-game test with fake friends (up to 4 players)
echo ==============================================
echo Close HITMAN before you continue.
echo.

set PY=
where py >nul 2>nul && set PY=py -3
if not defined PY where python >nul 2>nul && set PY=python
if not defined PY (
  echo Python 3 is not installed. Get it from https://www.python.org/downloads/ ^(tick "Add to PATH"^), then run this again.
  pause & exit /b 1
)

set GAME=%~1
if not defined GAME for /f "delims=" %%G in ('%PY% -I find_game.py') do set GAME=%%G
if not defined GAME (
  echo Could not find HITMAN 3 from Steam. Drag the "HITMAN 3" folder onto this file instead.
  pause & exit /b 1
)
echo Game: %GAME%
echo The test starts the game by itself, plays with a fake friend, closes it, and puts your files back.
echo Do not touch the mouse or keyboard until it says it's done ^(about 15-20 minutes^).
echo.
pause

%PY% -I tools\gametest\gametest.py --game "%GAME%" --version %KIT_VERSION% smoke npc partnerdown bodies restart pickup multi
set RESULT=%ERRORLEVEL%

for /f "delims=" %%R in ('dir /b /ad /o-d tools\gametest\results') do (set LAST=%%R& goto :got)
:got
if defined LAST powershell -NoProfile -Command "Compress-Archive -Force -Path 'tools\gametest\results\%LAST%\*' -DestinationPath '%~dp0test-result.zip'"
echo.
if "%RESULT%"=="0" (echo ALL CHECKS PASSED.) else (echo Some checks failed - that's what we need to know.)
echo Send this file back in the chat: %~dp0test-result.zip
pause
