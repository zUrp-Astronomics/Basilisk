#!/usr/bin/env bash
# Compiles and links the INDI driver through its CMakeLists.txt, as is, the way README.md builds it (cmake, then make),
# in build/ beside this script (recreated each time): build/indi_pinefeat_cef_focus. Run by the `indi` job of the CI;
# it runs from any directory. Requires cmake, make, g++, pkg-config, libindi-dev 2.x. It installs nothing; what the
# driver does is played by test.sh.
set -euo pipefail
ICI=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
build="$ICI/build"
rm -rf "$build"
cmake -S "$ICI" -B "$build"
make -C "$build"
