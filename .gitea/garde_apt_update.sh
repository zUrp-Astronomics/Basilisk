#!/usr/bin/env bash
# The guard of the three copies of apt_update, which must stay identical character for character: the one of
# .gitea/setup_host.sh (the `test` job and the probe), and those of the Tooling steps of the `indi` and `firmware` jobs
# of .gitea/workflows/ci.yml, written inline because apt runs there before git. This script fails if setup_host.sh
# does not hold exactly one, if ci.yml does not hold exactly two, or if a copy of ci.yml, once unindented, differs
# from that of setup_host.sh. Run by the `test` job of ci.yml and by the trial of the fallback
# (.gitea/workflows/trial-apt-repli.yml).
# It also guards the ESP-IDF image: the `container:` of ci.yml, which judges, and that of .github/workflows/firmware.yml,
# which builds the releases, must be one line each, the same once unindented. Otherwise a release is built by another
# ESP-IDF than the one the CI judged.
set -euo pipefail
ICI=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# copies <file> <prefix>: writes each definition of apt_update in the file, unindented, to <prefix>.1, <prefix>.2…
# and prints their count.
copies() {
    awk -v pre="$2" '
        !dans && /^ *apt_update\(\) \{$/ { dans = 1; n++; ind = index($0, "a") - 1; fin = substr($0, 1, ind) "}" }
        dans { print substr($0, ind + 1) > (pre "." n) }
        dans && $0 == fin { dans = 0 }
        END { print n + 0 }' "$1"
}

n=$(copies "$ICI/setup_host.sh" "$TMP/hote")
[ "$n" = 1 ] || { echo "setup_host.sh: $n definitions of apt_update, 1 expected" >&2; exit 1; }
n=$(copies "$ICI/workflows/ci.yml" "$TMP/ci")
[ "$n" = 2 ] || { echo "ci.yml: $n definitions of apt_update, 2 expected (jobs indi and firmware)" >&2; exit 1; }
for i in 1 2; do
    diff -u "$TMP/hote.1" "$TMP/ci.$i" || { echo "ci.yml: copy $i of apt_update differs from setup_host.sh" >&2; exit 1; }
done
echo "apt_update: three identical copies ($(wc -l < "$TMP/hote.1") lines)"

# image <file>: the file's `container:` lines naming the ESP-IDF image, unindented.
image() {
    sed -n 's/^ *\(container: *espressif\/idf:\)/\1/p' "$1"
}
ci=$(image "$ICI/workflows/ci.yml")
github=$(image "$ICI/../.github/workflows/firmware.yml")
for i in "$ci" "$github"; do
    [ -n "$i" ] && [ "$(printf '%s\n' "$i" | wc -l)" = 1 ] || { echo "the ESP-IDF image: one container line expected in each workflow, got: '$i'" >&2; exit 1; }
done
[ "$ci" = "$github" ] || { echo "the ESP-IDF image differs: ci.yml '$ci', firmware.yml '$github'" >&2; exit 1; }
echo "ESP-IDF image: the same in ci.yml and firmware.yml ($ci)"
