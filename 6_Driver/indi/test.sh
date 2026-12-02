#!/usr/bin/env bash
# What the CI demonstrates of the driver (README.md § What the CI demonstrates), in build-test/ beside this script
# (recreated each time). Run by the `indi` job of the CI; it runs from any directory.
#   1. the driver of this directory is the named upstream, then patches/fixes, then patches/basilisk: the two series,
#      removed from its files in reverse order, give back indilib's files at the named commit (their git blob
#      identifiers); applied on them, they give back its files, byte for byte;
#   2. each series follows indilib's style: the lines it touches pass astyle with the options of indilib's README, as
#      its scripts/check-codestyle.sh does;
#   3. the three states compiled without warnings (upstream, upstream and the fixes, the driver of this directory)
#      and played by test/test_driver.py against a fake Pinefeat controller, then the driver against a fake Basilisk
#      board.
# Requires git, g++, pkg-config, libindi-dev 2.x, astyle, python3. Reads nothing outside this directory.
set -euo pipefail
ICI=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

# The upstream targeted (UPSTREAM.md): indilib/indi at the commit of v2.2.5, drivers/focuser/pinefeat_cef.{h,cpp}
UPSTREAM_COMMIT=1dd9b34f24df6fd74ed45be17823fc937e192b47
UPSTREAM_BLOB_CPP=8ba29fef695e36f8c2267e27fbfea8a28556e03b
UPSTREAM_BLOB_H=4d99784cafa6f8375a65a096b11f42e1dc200449
ASTYLE_OPTIONS="--style=allman --align-reference=name --indent-switches --indent-modifiers --indent-classes"
ASTYLE_OPTIONS+=" --pad-oper --indent-col1-comments --lineend=linux --max-code-length=124"

work="$ICI/build-test"
rm -rf "$work"
mkdir -p "$work"
f=drivers/focuser

# A tree of indilib reduced to the driver: a git repository, so that git apply and astyle read the patches' paths there
arbre() {
    mkdir -p "$work/$1/$f"
    git -C "$work/$1" init -q
    git -C "$work/$1" config user.email test@localhost
    git -C "$work/$1" config user.name test
}

echo "── 1. The series on upstream ${UPSTREAM_COMMIT}"
arbre upstream
cp "$ICI/pinefeat_cef.h" "$ICI/pinefeat_cef.cpp" "$work/upstream/$f/"
mapfile -t fixes < <(ls "$ICI"/patches/fixes/*.patch)
mapfile -t basilisk < <(ls "$ICI"/patches/basilisk/*.patch)
for ((i = ${#basilisk[@]} - 1; i >= 0; i--)); do git -C "$work/upstream" apply -R "${basilisk[$i]}"; done
for ((i = ${#fixes[@]} - 1; i >= 0; i--)); do git -C "$work/upstream" apply -R "${fixes[$i]}"; done
for x in cpp:$UPSTREAM_BLOB_CPP h:$UPSTREAM_BLOB_H; do
    obtenu=$(git -C "$work/upstream" hash-object "$f/pinefeat_cef.${x%%:*}")
    if [ "$obtenu" != "${x#*:}" ]; then
        echo "pinefeat_cef.${x%%:*} without the series: blob $obtenu, upstream is ${x#*:}" >&2
        exit 1
    fi
done
git -C "$work/upstream" add -A && git -C "$work/upstream" commit -q -m upstream
echo "ok   without the two series, the files are upstream's (blobs $UPSTREAM_BLOB_CPP, $UPSTREAM_BLOB_H)"

# Each series applied by git am, commit by commit, on the state that precedes it; the style checked on the lines it
# touches (indilib's scripts/check-codestyle.sh: the modified functions, passed through astyle)
serie() {
    local nom=$1 avant=$2; shift 2
    cp -r "$work/$avant" "$work/$nom"
    git -C "$work/$nom" am -q "$@"
    local base
    base=$(git -C "$work/$avant" rev-parse HEAD)
    for x in h cpp; do
        local diff="$work/$nom.$x.diff"
        # shellcheck disable=SC2086
        git -C "$work/$nom" diff --function-context --unified=1 "$base" HEAD -- "$f/pinefeat_cef.$x" \
            | sed -e '/diff --git/,+3d;/^@@/d;/^-/d;s/^+/ /' | cut -d' ' -f2- > "$diff"
        # shellcheck disable=SC2086
        if ! astyle $ASTYLE_OPTIONS -n < "$diff" | diff -u "$diff" - > "$diff.style"; then
            echo "$nom: pinefeat_cef.$x is not in indilib's style" >&2
            cat "$diff.style" >&2
            exit 1
        fi
    done
    echo "ok   $nom: $# patch(es) applied by git am, indilib's style"
}
serie fixes upstream "${fixes[@]}"
serie final fixes "${basilisk[@]}"
for x in h cpp; do
    if ! cmp -s "$work/final/$f/pinefeat_cef.$x" "$ICI/pinefeat_cef.$x"; then
        echo "upstream, then the two series, do not give the pinefeat_cef.$x of this directory" >&2
        diff -u "$ICI/pinefeat_cef.$x" "$work/final/$f/pinefeat_cef.$x" >&2 || true
        exit 1
    fi
done
echo "ok   upstream, then the fixes, then the extension: the files of this directory"

echo "── 2. The three states compiled without warnings (libindi $(pkg-config --modversion libindi))"
for etat in upstream fixes final; do
    # shellcheck disable=SC2046
    g++ -std=c++17 -O1 -Wall -Wextra -Werror $(pkg-config --cflags libindi) -o "$work/$etat.bin" \
        "$work/$etat/$f/pinefeat_cef.cpp" -lindidriver
done
echo "ok   upstream.bin, fixes.bin, final.bin"

echo "── 3. The three states played"
echec=0
for jeu in "upstream pinefeat" "fixes pinefeat" "final pinefeat" "final basilisk"; do
    set -- $jeu
    echo "── $1, $2"
    python3 "$ICI/test/test_driver.py" "$work/$1.bin" "$1" "$2" || echec=1
done
exit $echec
