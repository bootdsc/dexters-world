@echo off
rem PlatformIO for this project.
rem   tools\pio.cmd run -e dexter
rem   tools\pio.cmd run -e dexter-dev -t upload --upload-port COMx
rem   tools\pio.cmd test -e native-render
rem This machine's settings come from local.env at the project root (see
rem local.env.example): a PlatformIO core, a cache folder and a host compiler
rem of its own when they are named there, else pio as the PATH has it.
setlocal
set MSYSTEM=
cd /d "%~dp0.."
if exist local.env for /f "usebackq eol=# tokens=1,* delims==" %%A in ("local.env") do if not defined %%A set "%%A=%%B"
if defined DW_CACHE if not exist "%DW_CACHE%\tmp" mkdir "%DW_CACHE%\tmp"
if defined DW_CACHE set "TMP=%DW_CACHE%\tmp"
if defined DW_CACHE set "TEMP=%DW_CACHE%\tmp"
if defined DW_CACHE set "PIP_CACHE_DIR=%DW_CACHE%\pip"
set "PIO=pio"
if defined DW_PIO_CORE set "PLATFORMIO_CORE_DIR=%DW_PIO_CORE%"
if defined DW_PIO_CORE set "IDF_TOOLS_PATH=%DW_PIO_CORE%\espressif"
if defined DW_PIO_CORE if exist "%DW_PIO_CORE%\penv\Scripts\pio.exe" set "PIO=%DW_PIO_CORE%\penv\Scripts\pio.exe"
set PYTHONIOENCODING=utf-8
rem Host compiler for the native test envs (pio test -e native).
if defined DW_HOST_CC set "PATH=%DW_HOST_CC%;%PATH%"
"%PIO%" %*
set RC=%ERRORLEVEL%
echo PIO EXIT %RC%
endlocal & exit /b %RC%
