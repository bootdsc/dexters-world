@echo off
rem PlatformIO for this project with every cache and temp on D:.
rem   tools\pio.cmd run -e dexter
rem   tools\pio.cmd run -e dexter-dev -t upload --upload-port COMx
rem   tools\pio.cmd test -e native-render
setlocal
set MSYSTEM=
set PLATFORMIO_CORE_DIR=D:\GLM\.pio-core
set IDF_TOOLS_PATH=D:\GLM\.pio-core\espressif
set TMP=D:\GLM\.cache\tmp
set TEMP=D:\GLM\.cache\tmp
set PIP_CACHE_DIR=D:\GLM\.cache\pip
set PYTHONIOENCODING=utf-8
rem Host compiler for the native test envs (pio test -e native-tft35).
set PATH=D:\GLM\.tools\llvm-mingw-20261020-msvcrt-x86_64\bin;%PATH%
cd /d "%~dp0.."
D:\GLM\.pio-core\penv\Scripts\pio.exe %*
set RC=%ERRORLEVEL%
echo PIO EXIT %RC%
endlocal & exit /b %RC%
