#!/bin/sh
# Artifact flash-script template; build.sh substitutes the chip target. Usage: sh flash.sh [PORT],
# with automatic port discovery when omitted. Write only the images in flash_args, whose NVS overlap
# is checked during packaging. Do not substitute the merged full image when preserving marks.
# esptool controls USB reset into download mode.
cd "$(dirname "$0")" || exit 1
if command -v esptool >/dev/null 2>&1; then e=esptool
elif command -v esptool.py >/dev/null 2>&1; then e=esptool.py
elif python3 -m esptool version >/dev/null 2>&1; then e="python3 -m esptool"
else
    # Language: the first non-empty of LC_ALL, LC_MESSAGES, LANG (POSIX precedence); French when it starts with fr.
    case "${LC_ALL:-${LC_MESSAGES:-$LANG}}" in
    fr*) echo "esptool introuvable : pip install esptool, ou l'exécutable autonome d'Espressif (https://github.com/espressif/esptool/releases) dans le PATH" >&2 ;;
    *) echo "esptool not found: pip install esptool, or Espressif's standalone executable (https://github.com/espressif/esptool/releases) in the PATH" >&2 ;;
    esac
    exit 1
fi
exec $e --chip @TARGET@ -b 460800 ${1:+-p "$1"} write_flash @flash_args
