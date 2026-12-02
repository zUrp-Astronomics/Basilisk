#!/usr/bin/env bash
# The 4_Firmware/ suite: the same command locally and in the `firmware` job of .gitea/workflows/ci.yml,
# `bash 4_Firmware/run.sh`. Sources and header paths are read from sim/test/programs.sh, as mutants.sh reads them.
#
# 1. each shared header of 4_Firmware/include compiles alone, included twice; the pin table
#    (components/phy/pins.h) compiles for the esp32c3 target, and a target without a table (the ESP32, none) fails
#    with its message;
# 2. the fake 135 and its tests compile without a warning (-Werror);
# 3. test_lens135: the behaviours of the reference and the faults, both ways;
#    test_lens_std: the standard fake lens (Tamron F051, sim/lens_std.c) driven directly, without a simulated PHY;
#    test_phy: the PHY boundary common to both PHYs (codec, E_FRAMING), E_BUS injected, D2;
#    test_bench_core: the bench_core allowlist, then the "bench_core alone sends" guard
#    (sim/test/send_guard.sh), on the repository and on a faulty copy;
#    test_duration_guard: the duration guard of the programs below (sim/test/duration_guard.h, processor time): a
#    program suspended for longer than its guard finishes normally, a loop is stopped;
# 4. replay: the fake 135 against the real traces of traces/ (read in place);
#    test_journal: the debug log alone, on a test clock;
#    test_led: the status LED computation (components/led/led.c), sequences of snapshots replayed, without PWM;
#    test_sht40: the SHT40 of the v1.0 board (components/sensor/sht40.c) against the bit-level fake sensor
#    (sim/sht40_sim.c);
#    test_store: the board's store (components/store/store.c) against a simulated ESP-IDF (sim/idf): absence and
#    error on read, the NVS state at init, the writes;
#    test_session_script: SESSION and TRANSACTION against a minimal responder (sim/test/phy_script.c), and the Samyang
#    list published by 7_Docs/PROTOCOL.md (PROTOCOL, read in place);
#    test_session135: SESSION and TRANSACTION against the fake 135, init requests compared with the traces;
#    test_host: the HOST layer against a scripted session, the lines the page sends, the patterns it applies to the
#    replies, its stops and its lens names (the bench page, PAGE, read in place), then copies of the page with one fact changed, which must fail it;
#    test_host135: lines played through HOST, SESSION and the fake 135;
#    test_std: SESSION, TRANSACTION and HOST against the fake F051; the scenarios whose expected value does not hold
#    are listed in sim/test/findings_std.txt, which test_std reads and prints: green while each failure is listed,
#    red if a listed scenario passes;
#    test_stop_goto135: a stop then a goto at each phase of the VD cycle, against the fake 135, judged on the frames
#    sent and the lens position; every case must be right;
# 5. under ASan and UBSan: each program of 3 and 4 recompiled with -fsanitize=address,undefined and replayed; a
#    detected error fails it (the duration guard raised, GUARD_S);
# 6. mutants: mutants.sh looks for the original text in the code only, comments ignored, inside the function the
#    block names (sim/test/test_mutants.sh, on a toy source); each mutation of sim/test/mutations.txt and of
#    sim/test/mutations_std.txt must fail its program (sim/test/mutants.sh); not run under LCARS_PROBE=1 (the
#    relevance probe, 7_Docs/SUITES.md);
# 7. the release tooling (sim/test/test_release.py): the NVS guard (nvs_guard.py, which build.sh runs on the build's
#    flash_args) on a hand-written table, the build's entries and faulty copies; the manifest (manifest.py) compared
#    with a hand-written expected value;
# 8. the pin map (sim/test/test_pins.py): pins.h, the tables of the manual and the board's netlist against a hand-written
#    table, then faulty copies.
# Requirements: gcc, with its libasan and libubsan libraries (step 5); python3 (steps 7 and 8). Nothing is written into
# the repository (compilation in a temporary directory). Read in place: the lens traces (traces/), CMakeLists.txt
# (PROJECT_VER) and, outside 4_Firmware/, the bench page, 7_Docs/PROTOCOL.md, the manual and the Gerber archive.
# Runs from any directory: paths start from this script's. Each program receives as arguments what it reads
# (program_args, sim/test/programs.sh); mutants.sh receives TRACES, PAGE, VERSION and PROTOCOL.
set -euo pipefail
F2=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
TRACES="$F2/traces"
VERSION="$F2/CMakeLists.txt"
# The bench page, whose reply patterns (expectFor) test_host reads: it belongs to the 5_App component.
PAGE="$F2/../5_App/emount-bench.html"
# The USB contract, whose list of recognised Samyang test_session_script compares with its own.
PROTOCOL="$F2/../7_Docs/PROTOCOL.md"
# The manual's signal tables and the archive of the board's netlist, which test_pins.py compares with its own table.
MANUAL="$F2/../7_Docs/MANUAL.md"
MANUAL_FR="$F2/../7_Docs/MANUAL.fr.md"
GERBER="$F2/../1_Board/Basilisk-v1.0_3-Gerber.zip"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
CFLAGS=(-std=c11 -Wall -Wextra -Wpedantic -Werror -O2)
. "$F2/sim/test/programs.sh"
program_includes "$F2"
CFLAGS+=("${INCLUDES[@]}")

echo "== shared headers (include/)"
for h in "$F2"/include/*.h; do
    name=$(basename "$h")
    printf '#include "%s"\n#include "%s"\nint main(void) { return 0; }\n' "$name" "$name" > "$OUT/header.c"
    gcc "${CFLAGS[@]}" "$OUT/header.c" -o "$OUT/header"
    echo "   $name: compiles alone"
done

echo "== pins: the v1.0 board table (components/phy/pins.h), a target without a table does not compile"
mkdir -p "$OUT/target"
printf '#include "pins.h"\ntypedef int pins_t;\n' > "$OUT/target/pins.c"
printf '#define CONFIG_IDF_TARGET_ESP32C3 1\n' > "$OUT/target/sdkconfig.h"
gcc "${CFLAGS[@]}" -fsyntax-only -I"$OUT/target" "$OUT/target/pins.c"
echo "   target esp32c3: its table compiles"
expected="no pin table for this ESP-IDF target: add its own in components/phy/pins.h"
for target in CONFIG_IDF_TARGET_ESP32 ""; do
    printf '%s\n' "${target:+#define $target 1}" > "$OUT/target/sdkconfig.h"
    if gcc "${CFLAGS[@]}" -fsyntax-only -I"$OUT/target" "$OUT/target/pins.c" 2> "$OUT/target/cc.log"; then
        echo "   FAILURE: a target without a table (${target:-no target}) compiles"
        exit 1
    fi
    if ! grep -qF "$expected" "$OUT/target/cc.log"; then
        echo "   FAILURE: the target ${target:-(none)} fails without the expected message:"
        sed 's/^/      /' "$OUT/target/cc.log"
        exit 1
    fi
    echo "   ${target:-no target}: refused, '$expected'"
done

echo "== fake Samyang AF 135: behaviours and faults"
program_sources "$F2" test_lens135
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_lens135"
program_args "$F2" test_lens135
"$OUT/test_lens135" "${ARGS[@]}"

echo "== fake standard lens (Tamron F051): behaviours, physical layer and faults, without a simulated PHY"
program_sources "$F2" test_lens_std
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_lens_std"
program_args "$F2" test_lens_std
"$OUT/test_lens_std" "${ARGS[@]}"

echo "== PHY boundary: the common codec (components/phy/phy_common.c)"
program_sources "$F2" test_phy
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_phy"
program_args "$F2" test_phy
"$OUT/test_phy" "${ARGS[@]}"

echo "== bench_core: the whitelist (spec § 7.1.3)"
program_sources "$F2" test_bench_core
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_bench_core"
program_args "$F2" test_bench_core
"$OUT/test_bench_core" "${ARGS[@]}"

echo "== the duration guard: a suspension does not kill, a loop does (sim/test/duration_guard.h)"
program_sources "$F2" test_duration_guard
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_duration_guard"
program_args "$F2" test_duration_guard
"$OUT/test_duration_guard" "${ARGS[@]}"

echo "== bench_core, the only caller of the PHY send in the firmware (spec § 2, § 7)"
bash "$F2/sim/test/send_guard.sh" "$F2"
echo "   the repository: no send outside bench_core"
mkdir -p "$OUT/guard/components/faulty"
cp -r "$F2/include" "$F2/components" "$OUT/guard/"
printf '#include "bsk_phy.h"\nvoid faulty(const bsk_frame_t *f) { bsk_phy_send(f); }\n' > "$OUT/guard/components/faulty/faulty.c"
if bash "$F2/sim/test/send_guard.sh" "$OUT/guard" > /dev/null; then
    echo "   FAILURE: the guard lets a direct call to PHY through (components/faulty/faulty.c)"
    exit 1
fi
echo "   self-test: a direct call to PHY placed in a copy is refused"

echo "== fake Samyang AF 135: replay against the traces (traces/)"
program_sources "$F2" replay
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/replay"
program_args "$F2" replay
"$OUT/replay" "${ARGS[@]}"

echo "== the debug log (spec § 4.5.5): its form, its bounds"
program_sources "$F2" test_journal
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_journal"
program_args "$F2" test_journal
"$OUT/test_journal" "${ARGS[@]}"

echo "== the status LED: the computation, sequences of snapshots replayed (components/led/led.c)"
program_sources "$F2" test_led
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_led"
program_args "$F2" test_led
"$OUT/test_led" "${ARGS[@]}"

echo "== the SHT40 of the v1.0 board: the real code (components/sensor/sht40.c) against the bit-level fake sensor"
program_sources "$F2" test_sht40
gcc "${CFLAGS[@]}" "${SOURCES[@]}" -o "$OUT/test_sht40"
program_args "$F2" test_sht40
"$OUT/test_sht40" "${ARGS[@]}"

echo "== the board's store: the real code (components/store/store.c) against a simulated ESP-IDF (sim/idf)"
program_sources "$F2" test_store
gcc "${CFLAGS[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/test_store"
program_args "$F2" test_store
"$OUT/test_store" "${ARGS[@]}"

echo "== SESSION and TRANSACTION: through a scripted PHY (sim/test/phy_script.c)"
program_sources "$F2" test_session_script
gcc "${CFLAGS[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/test_session_script"
program_args "$F2" test_session_script
"$OUT/test_session_script" "${ARGS[@]}"

echo "== SESSION and TRANSACTION: against the fake 135 (init requests compared with the traces)"
program_sources "$F2" test_session135
gcc "${CFLAGS[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/test_session135"
program_args "$F2" test_session135
"$OUT/test_session135" "${ARGS[@]}"

echo "== the HOST layer: the translation against a scripted session, the patterns of the bench page"
program_sources "$F2" test_host
gcc "${CFLAGS[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/test_host"
program_args "$F2" test_host
"$OUT/test_host" "${ARGS[@]}"

# page_drift <what the copy gets wrong> <sed expression>: a copy of the page with one fact changed must fail test_host
# with its failed-check status, otherwise the comparison holds on nothing. The page and its copies are compared so that
# a text that left the page is refused, not silently passed.
page_drift() {
    local rc=0
    sed "$2" "$PAGE" > "$OUT/page.html"
    if cmp -s "$PAGE" "$OUT/page.html"; then
        echo "   FAILURE: self-test without effect, the page no longer holds the text of: $1"
        exit 1
    fi
    "$OUT/test_host" "$OUT/page.html" "$VERSION" > /dev/null || rc=$?
    if [ "$rc" -ne 1 ]; then
        echo "   FAILURE: test_host exits with $rc on a page where $1"
        exit 1
    fi
    echo "   self-test: a page where $1 is refused"
}
page_drift "the pattern of g refuses stall" 's/return \/^(ok|aborted|stall|unconfirmed|-)\$\//return \/^(ok|aborted|-)\$\//'
page_drift "a button sends a line HOST does not know" "s/ask('q')/ask('SNIFF ON')/"
page_drift "CAPTURE DUMP is not sent" "s/ask('CAPTURE DUMP')/ask('v')/"
page_drift "a line is written in a form the extraction does not read" "s/ask('q')/ask(\"q\")/"
page_drift "a line is longer than the test holds" "s/ask('q')/ask('q and twenty more characters')/"
page_drift "a stop of FSTOPS differs from the firmware's" 's/const FSTOPS=\[1,1.1,/const FSTOPS=[1,1.2,/'
page_drift "FSTOPS lacks the firmware's last stop" 's/,36,40,45\];/,36,40];/'
page_drift "a lens name differs from the firmware's" 's/13:"Samyang AF 35-150mm F2-2.8"/13:"Samyang AF 35-150mm F2"/'
page_drift "a lens name is missing" 's/13:"Samyang AF 35-150mm F2-2.8",//'
page_drift "a lens name is added" 's/const LENS_NAMES={/const LENS_NAMES={4:"A lens the firmware does not name",/'

echo "== the HOST layer end to end: lines through SESSION, MOTION and the fake 135"
program_sources "$F2" test_host135
gcc "${CFLAGS[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/test_host135"
program_args "$F2" test_host135
"$OUT/test_host135" "${ARGS[@]}"

echo "== the firmware against the fake F051: SESSION, TRANSACTION, HOST; the findings (sim/test/findings_std.txt)"
program_sources "$F2" test_std
gcc "${CFLAGS[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/test_std"
program_args "$F2" test_std
"$OUT/test_std" "${ARGS[@]}"

echo "== q then goto at each phase of the VD cycle, against the fake 135: the frames sent and the lens position"
program_sources "$F2" test_stop_goto135
gcc "${CFLAGS[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/test_stop_goto135"
program_args "$F2" test_stop_goto135
"$OUT/test_stop_goto135" "${ARGS[@]}"

# Step 5: the suite also runs under ASan and UBSan. Each program of 3 and 4, recompiled with its sources and options,
# plus -fsanitize=address,undefined: any detected error (overflow, null pointer passed to memcpy, out-of-range shift,
# leak…) stops the program with a failure (-fno-sanitize-recover).
# The sanitizers slow test_session135 beyond the 10 s of processor time of its guard: GUARD_S raises it, for this pass only.
echo "== under ASan and UBSan: each program of the suite, recompiled and replayed"
SAN=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -DGUARD_S=60)
for p in test_lens135 test_lens_std test_phy test_bench_core test_duration_guard replay test_journal test_led test_sht40 test_store test_session_script \
         test_session135 test_host test_host135 test_std test_stop_goto135; do
    program_sources "$F2" "$p"
    gcc "${CFLAGS[@]}" "${SAN[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$OUT/san_$p"
    program_args "$F2" "$p"
    if ! "$OUT/san_$p" "${ARGS[@]}" > "$OUT/san_$p.log" 2>&1; then
        tail -n 40 "$OUT/san_$p.log"
        echo "   FAILURE: $p under ASan and UBSan"
        exit 1
    fi
    echo "   $p: no error"
done

# Under the relevance probe (.gitea/workflows/probe-test-relevance.yml, the only one to set LCARS_PROBE=1), step 6 is
# not run: the probe asks whether the suite notices the removal of delivered code, and every program a mutant targets
# is already run, on the tree's code, in 3, 4 and 5; the mutants measure the strength of the tests, which the
# `firmware` job judges on every pull request. Played twice, they would take the probe past its job's time limit
# without a verdict (7_Docs/SUITES.md). Everywhere else, the step runs.
if [ "${LCARS_PROBE:-}" = 1 ]; then
    echo "== mutants: not run under the relevance probe (LCARS_PROBE=1)"
else
    echo "== mutants: the original text looked for in the code only, in its function, a toy source (sim/test/test_mutants.sh)"
    bash "$F2/sim/test/test_mutants.sh"

    echo "== mutants (sim/test/mutations.txt, sim/test/mutations_std.txt)"
    bash "$F2/sim/test/mutants.sh" "$TRACES" "$PAGE" "$VERSION" "$PROTOCOL"
fi

echo "== the release tooling: the NVS guard (nvs_guard.py), the manifest (manifest.py)"
python3 "$F2/sim/test/test_release.py" "$F2/manifest.py" "$F2/nvs_guard.py"

echo "== the pin map: pins.h, the manual (EN, FR) and the netlist against a hand-written table"
python3 "$F2/sim/test/test_pins.py" "$F2/components/phy/pins.h" "$MANUAL" "$MANUAL_FR" "$GERBER"
