@echo off
rem Live play on the PC: starts tools\live\serve.py (127.0.0.1 only, no window)
rem and opens the game in its own window. The page reloads itself on a new build
rem and keeps the world. Closing the window leaves the server running; stop it
rem with stop-live.cmd. The browser and the temp folder come from local.env
rem (see local.env.example).
setlocal
set "HERE=%~dp0"
if exist "%HERE%local.env" for /f "usebackq eol=# tokens=1,* delims==" %%A in ("%HERE%local.env") do if not defined %%A set "%%A=%%B"
if defined DW_CACHE if not exist "%DW_CACHE%\tmp" mkdir "%DW_CACHE%\tmp"
if defined DW_CACHE set "TMP=%DW_CACHE%\tmp"
if defined DW_CACHE set "TEMP=%DW_CACHE%\tmp"
set "PYTHONDONTWRITEBYTECODE=1"
start "" pythonw "%HERE%tools\live\serve.py" --open
