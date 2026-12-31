@echo off
setlocal
set "PY=%LOCALAPPDATA%\OpenRAC Launcher\openrac\python\python.exe"
if not exist "%PY%" (
    echo OpenRAC's bundled Python was not found. Open the OpenRAC Launcher first.
    pause
    exit /b 1
)
"%PY%" -I "%~dp0prepare-models.py" "%~dp0..\.." "%~dp0." "%TEMP%\model-scales.hpp"
echo.
pause
