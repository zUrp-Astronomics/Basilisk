#!/usr/bin/env bash
# Build the ESP32-C3 firmware with the loaded ESP-IDF environment: bash 4_Firmware/build.sh.
# Generated build files and sdkconfig stay under build/esp32c3. Validate logging levels, watchdog
# initialization/panic and UART ISR placement in both generated configuration representations before
# packaging.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
command -v idf.py >/dev/null || { echo "idf.py not found: load ESP-IDF (. \$IDF_PATH/export.sh)" >&2; exit 2; }
[ $# -eq 0 ] || { echo "usage: bash 4_Firmware/build.sh (no argument: the esp32c3 target, the only one)" >&2; exit 2; }
target=esp32c3

echo "== $target"
build="$HERE/build/$target"
rm -rf "$build"
idf.py -C "$HERE" -B "$build" -DIDF_TARGET="$target" -DSDKCONFIG="$build/sdkconfig" build

mute=0
for o in CONFIG_LOG_DEFAULT_LEVEL CONFIG_LOG_MAXIMUM_LEVEL CONFIG_BOOTLOADER_LOG_LEVEL; do
    if ! grep -qx "$o=0" "$build/sdkconfig" || ! grep -qx "#define $o 0" "$build/config/sdkconfig.h"; then
        echo "$target: console not muted: $o is not 0 in the build's sdkconfig or sdkconfig.h" >&2
        mute=1
    fi
done
[ "$mute" -eq 0 ]
echo "$target: console muted: log (default and maximum) and bootloader at 0 in the build's sdkconfig and sdkconfig.h"

safe=0
for o in CONFIG_ESP_TASK_WDT_INIT CONFIG_ESP_TASK_WDT_PANIC CONFIG_UART_ISR_IN_IRAM; do
    if ! grep -qx "$o=y" "$build/sdkconfig" || ! grep -qx "#define $o 1" "$build/config/sdkconfig.h"; then
        echo "$target: safety: $o is not set in the build's sdkconfig or sdkconfig.h" >&2
        safe=1
    fi
done
[ "$safe" -eq 0 ]
echo "$target: safety: watchdog initialised and panicking, UART ISR in IRAM, in the build's sdkconfig and sdkconfig.h"

# Package a flat artifact with project, version and target in each image name. Rewrite flash_args
# accordingly and fail if the build contains an unexpected or missing image, so packaging cannot
# silently omit it.
art="$build/artefact"
mkdir "$art"
name=$(python - "$build" "$target" "$art" <<'PY'
import json, os, shutil, sys
build, target, art = sys.argv[1:]
d = json.load(open(os.path.join(build, "project_description.json")))
name = "%s-v%s-%s" % (d["project_name"], d["project_version"], target)
names = {"bootloader/bootloader.bin": name + "-bootloader.bin",
         "partition_table/partition-table.bin": name + "-partition-table.bin",
         d["app_bin"]: name + ".bin"}
lines = open(os.path.join(build, "flash_args")).read().split("\n")
out = [lines[0]]
for l in filter(None, lines[1:]):
    address, path = l.split()
    shutil.copyfile(os.path.join(build, path), os.path.join(art, names[path]))
    out.append("%s %s" % (address, names.pop(path)))
assert not names, "flash_args does not list %s" % sorted(names)
open(os.path.join(art, "flash_args"), "w").write("\n".join(out) + "\n")
print(name)
PY
)
# Reject flash_args entries that overlap the built NVS partition (nvs_guard.py); the supplied
# flash scripts use these separate images to preserve marks.
python "$HERE/nvs_guard.py" "$art/flash_args" "$build/partition_table/partition-table.bin"
# The merged image is written at zero and fills inter-image gaps, including NVS, with 0xFF. Flashing
# it resets marks; the supplied scripts use flash_args instead.
(cd "$art" && python -m esptool --chip "$target" merge_bin -o "$name-full.bin" @flash_args)
sed "s/@TARGET@/$target/" "$HERE/flash/flash.sh" > "$art/flash.sh"
sed -e "s/@TARGET@/$target/" -e 's/$/\r/' "$HERE/flash/flash.cmd" > "$art/flash.cmd"
echo "$target: artefact:" $(cd "$art" && ls)
