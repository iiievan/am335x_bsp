@echo off
setlocal EnableExtensions DisableDelayedExpansion

if /I "%~1"=="--help" goto usage
if /I "%~1"=="-h" goto usage
if not "%~2"=="" goto invalid_args

set "EXAMPLE=%~1"
if not defined EXAMPLE set "EXAMPLE=edma_test"
set "ATTACH_CFG=%~dp0examples\%EXAMPLE%\openocd\sd_attach.cfg"
if /I "%EXAMPLE%"=="ddr_lab" set "ATTACH_CFG=%~dp0examples\bootloader\openocd\ddr_lab_attach.cfg"
if not exist "%ATTACH_CFG%" (
    echo OpenOCD configuration not found: "%ATTACH_CFG%" 1>&2
    exit /b 1
)

if not defined AM335X_OPENOCD set "AM335X_OPENOCD=C:\Tools\xpack-openocd-0.12.0-7\bin\openocd.exe"
if not exist "%AM335X_OPENOCD%" (
    echo OpenOCD executable not found: "%AM335X_OPENOCD%" 1>&2
    echo Set AM335X_OPENOCD to the full path of the portable openocd.exe. 1>&2
    exit /b 1
)

"%AM335X_OPENOCD%" -f "%ATTACH_CFG%"
exit /b %errorlevel%

:invalid_args
echo Usage: openocd_attach.cmd [example] 1>&2
exit /b 2

:usage
echo Usage: openocd_attach.cmd [example]
echo Default example: edma_test
exit /b 0
