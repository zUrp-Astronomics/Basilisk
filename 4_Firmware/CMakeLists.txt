# ESP-IDF firmware project; build.sh owns target selection and packaging.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Project warning policy, defined only here. ESP-IDF sets -Wall -Werror=all -Wextra, but neither -Wconversion nor
# -Wshadow, and its -Wextra is not fatal. Applied by the components that call it after idf_component_register: host,
# led, phy, sensor, store and main. session, txn, journal and bench_core do not call it: the host suite compiles them
# with its own options (4_Firmware/run.sh). An ESP-IDF header that trips it is exempted at its include, by name:
# hal/gpio_ll.h in components/phy/phy.c.
function(bsk_warnings target)
    target_compile_options(${target} PRIVATE -Wextra -Wconversion -Wshadow -Werror=extra -Werror=conversion -Werror=shadow)
endfunction()

# Single source of the firmware version that v returns: <major>.<minor>, without a suffix (7_Docs/PROTOCOL.md § 2).
set(PROJECT_VER "1.3")
project(basilisk_FW)   # Firmware name: its binary, the application header and the delivered files (build.sh).
