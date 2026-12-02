#!/usr/bin/env bash
# The guard that no transmission to the lens bypasses bench_core, the allowlist of what the board may send (the
# interlock of components/bench_core/bench_core.c). Run by 4_Firmware/run.sh, on the repository, then on a copy where
# a forbidden call is planted, which it must reject.
#
# send_guard.sh <firmware root>: fails if a firmware file (.c, .h outside sim/) names bsk_phy_send anywhere other than
# where it is declared (include/bsk_phy.h), defined (components/phy/phy.c) and called
# (components/bench_core/bench_core.c). sim/ is the host bench: it plays the board without its firmware, and is never
# compiled for it.
set -euo pipefail
r=$1
outside=$(cd "$r" && grep -rlw --include='*.c' --include='*.h' bsk_phy_send . |
    grep -v -e '^\./sim/' -e '^\./include/bsk_phy\.h$' -e '^\./components/phy/phy\.c$' \
            -e '^\./components/bench_core/bench_core\.c$' || true)
if [ -n "$outside" ]; then
    echo "   send outside bench_core: $outside"
    exit 1
fi
