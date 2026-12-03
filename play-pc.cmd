@echo off
rem Opens the browser build (web\dist\index.html) in its own window to play on the PC.
rem The browser profile and its cache stay in dev\ (gitignored); nothing goes to the system drive's profile.
setlocal
set "HERE=%~dp0"
set "URLPATH=%HERE:\=/%"
set "TMP=D:\GLM\.cache\tmp"
set "TEMP=D:\GLM\.cache\tmp"
start "" "D:\GLM\vsr-play\bin\chromium\chrome.exe" --user-data-dir="%HERE%dev\play-profile" --disk-cache-dir="%HERE%dev\play-profile\cache" --no-first-run --no-default-browser-check --disable-features=Translate --window-position=0,0 --start-maximized --app="file:///%URLPATH%web/dist/index.html"
