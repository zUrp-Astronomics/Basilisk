#!/usr/bin/env bash
# The tests of the bench page (emount-bench.html), without a board: test/test_app_vm.cjs (the page's transport in a
# Node VM, on real frames of the lens) and test/test_app.js (the page in Chromium, against a fake Web Serial port).
# The first command of § Test of CLAUDE.md, run as is by the `test` job of .gitea/workflows/ci.yml and by
# .gitea/workflows/probe-test-relevance.yml.
#
# Runs every test, even after a failure, so that one run shows everything that breaks; exits 1 if any failed.
# Prerequisites: node; for test_app.js, the `playwright` module (npm install at the repository root) and a Chromium
# under /opt/pw-browsers/chromium-*/ or named by CHROMIUM_PATH. Paths start from this script's directory.
set -uo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# The lens traces, read in place by test_app_vm.cjs: they belong to the firmware.
TRACES="$HERE/../4_Firmware/traces"
# The format of the page's recording file, which the file names: test_app_vm.cjs checks it documents what the page writes.
RECORDING="$HERE/../7_Docs/RECORDING.md"

failed=()
run() {
    echo "===== $* ====="
    if "$@"; then echo "----- green: $*"; else echo "----- RED (exit $?): $*"; failed+=("$*"); fi
}

run node "$HERE/test/test_app_vm.cjs" "$TRACES" "$RECORDING"
run node "$HERE/test/test_app.js"

if [ "${#failed[@]}" -ne 0 ]; then
    echo "===== ${#failed[@]} red test(s):"
    printf '  %s\n' "${failed[@]}"
    exit 1
fi
echo "===== bench page: all green"
