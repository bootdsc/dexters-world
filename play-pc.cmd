@echo off
rem Opens the browser build (web\dist\index.html) in its own window to play on the PC.
rem The browser profile and its cache stay in dev\ (gitignored); nothing goes to the system drive's profile.
rem The browser is DW_CHROME from local.env (see local.env.example); with none set, the page opens in the default browser.
setlocal
set "HERE=%~dp0"
set "URLPATH=%HERE:\=/%"
if exist "%HERE%local.env" for /f "usebackq eol=# tokens=1,* delims==" %%A in ("%HERE%local.env") do if not defined %%A set "%%A=%%B"
if defined DW_CACHE if not exist "%DW_CACHE%\tmp" mkdir "%DW_CACHE%\tmp"
if defined DW_CACHE set "TMP=%DW_CACHE%\tmp"
if defined DW_CACHE set "TEMP=%DW_CACHE%\tmp"
if not defined DW_CHROME start "" "%HERE%web\dist\index.html"
if defined DW_CHROME start "" "%DW_CHROME%" --user-data-dir="%HERE%dev\play-profile" --disk-cache-dir="%HERE%dev\play-profile\cache" --no-first-run --no-default-browser-check --disable-features=Translate --window-position=0,0 --start-maximized --app="file:///%URLPATH%web/dist/index.html"
