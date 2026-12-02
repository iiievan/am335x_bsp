@echo off
setlocal DisableDelayedExpansion
set "SCRIPT=%~dp0prepare_sd_card.py"
if not exist "%SCRIPT%" (
    echo Put prepare_sd_card.cmd and prepare_sd_card.py in the same tools folder.
    exit /b 2
)

where py.exe >nul 2>&1
if errorlevel 1 goto python
py -3 -c "import sys; sys.exit(sys.version_info < (3, 8))" >nul 2>&1
if errorlevel 1 goto python
py -3 "%SCRIPT%" %*
exit /b %errorlevel%

:python
where python.exe >nul 2>&1
if errorlevel 1 goto missing
python -c "import sys; sys.exit(sys.version_info < (3, 8))" >nul 2>&1
if errorlevel 1 goto missing
python "%SCRIPT%" %*
exit /b %errorlevel%

:missing
echo Python 3.8 or newer is required. Enable py.exe or python.exe in PATH.
exit /b 2
