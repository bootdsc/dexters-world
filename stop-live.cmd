@echo off
rem Stops the live play server that play-live.cmd started (matched by its
rem command line, so no other Python is touched).
powershell -NoProfile -Command "Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -match 'tools\\live\\serve\.py' } | ForEach-Object { Stop-Process -Id $_.ProcessId }"
