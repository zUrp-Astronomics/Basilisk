#!/usr/bin/env bash
# The reproductions of C01 and C02 of 4_Firmware/verification/V1-defauts-contrats.md: repro_v1.c,
# compiled as the suite compiles test_host135 (its sources, read from sim/test/programs.sh, its program replaced by
# repro_v1.c, plus the rogue lens), then run. Outside the suite and the CI, like the rest of the bench (README.md): a
# judged scenario that shows its defect returns 1 (each holds on this code, and the suite replays them); a control
# (the same bench without the fault) holds.
#
#   repro_v1.sh <out> [c01-control|c01-now|c01-held|c01-write|c02-control|c02-focal|c02-loss|all]
#
# <out> is a directory outside the repository, where the program is compiled. Paths start from this script: it runs
# from any directory.
# Outside sim/fuzz/, it reads the firmware sources and their list, sim/test/programs.sh, under the root of 4_Firmware/,
# set below.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
F2=$(cd "$HERE/../.." && pwd)
CFLAGS=(-std=c11 -Wall -Wextra -Wpedantic -Werror -O2)
SAN=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)   # run.sh, without GUARD_S

[ $# -ge 1 ] && [ $# -le 2 ] || { sed -n '2,11p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 2; }
out=$1
mkdir -p "$out"
(
    . "$F2/sim/test/programs.sh"
    program_includes "$F2"
    program_sources "$F2" test_host135
    last=${SOURCES[${#SOURCES[@]}-1]}
    [ "$last" = "$F2/sim/test/test_host135.c" ] || { echo "repro_v1.sh: the test_host135 list changed ($last)" >&2; exit 2; }
    unset 'SOURCES[${#SOURCES[@]}-1]'
    gcc "${CFLAGS[@]}" "${SAN[@]}" "${INCLUDES[@]}" "${SOURCES[@]}" "$HERE/rogue_lens.c" "$HERE/repro_v1.c" \
        -Wl,--wrap=bsk_phy_send,--wrap=bsk_phy_poll,--wrap=session_ack -lm -o "$out/repro_v1"
)
"$out/repro_v1" "${2:-all}"
