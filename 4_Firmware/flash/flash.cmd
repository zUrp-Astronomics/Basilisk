@echo off
rem Windows artifact flash-script template; build.sh substitutes the chip target and converts line
rem endings. Usage: flash.cmd [PORT], with automatic discovery when omitted. Write the separately
rem packaged images from flash_args, checked for NVS overlap during packaging; the merged full image
rem would reset marks. esptool controls USB reset into download mode.
setlocal
cd /d "%~dp0"
set "PORT="
if not "%~1"=="" set "PORT=-p %~1"
set "E="
where esptool >nul 2>nul && set "E=esptool"
if not defined E (where esptool.py >nul 2>nul && set "E=esptool.py")
if not defined E (python -m esptool version >nul 2>nul && set "E=python -m esptool")
if not defined E (py -m esptool version >nul 2>nul && set "E=py -m esptool")
if not defined E (
    echo esptool not found: pip install esptool, or Espressif's standalone executable ^(https://github.com/espressif/esptool/releases^) in this folder or the PATH 1>&2
    exit /b 1
)
%E% --chip @TARGET@ -b 460800 %PORT% write_flash @flash_args
exit /b %errorlevel%
