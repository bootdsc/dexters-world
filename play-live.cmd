@echo off
rem Live play on the PC: starts tools\live\serve.py (127.0.0.1 only, no window)
rem and opens the game in its own window. The page reloads itself on a new build
rem and keeps the world. Closing the window leaves the server running; stop it
rem with stop-live.cmd.
setlocal
set "HERE=%~dp0"
set "TMP=D:\GLM\.cache\tmp"
set "TEMP=D:\GLM\.cache\tmp"
set "PYTHONDONTWRITEBYTECODE=1"
start "" pythonw "%HERE%tools\live\serve.py" --open
