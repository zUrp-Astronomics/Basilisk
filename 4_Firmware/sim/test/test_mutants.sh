#!/usr/bin/env bash
# The test of mutants.sh's anchoring rules (at the top of sim/test/mutants.sh): on a toy source, the original text of
# a block is looked for on the code only, in the function the block names. Run by 4_Firmware/run.sh, before the
# mutants.
#
# Runs a copy of sim/test/mutants.sh in a toy tree (temporary directory, nothing is written into the repository): the
# script locates itself by its own path, and reads there the toy's programs.sh, mutations.txt and mutations_std.txt.
# The toy: one() and two() carry the same two lines, x() two twin pairs that only a comment tells apart, three() fits on
# one line, BASE is a macro; the program prints the four values, which tells which one is mutated.
# 1. an anchor of two code lines, named in one(), finds its line, and its mutant is killed, when the comments of the
#    source have changed: a trailing comment rewritten, a two-line comment inserted between the two lines of the
#    anchor, a `//` added; the same anchor, on the source before then on the source after;
# 2. the same anchor named in two() mutates two() and leaves one(); without a function, present twice in the file, it
#    is refused;
# 3. an anchor that appears only once in the text of x(), but twice in its code (a comment separated its two lines from
#    their twins), is refused;
# 4. a function unknown to the file is refused; an anchor inside a function, without naming it, is refused;
# 5. a macro, outside any function, is mutated without a function; a one-line function is mutated; an anchor that
#    overflows the closing brace of its function is not found there, refused;
# 6. an anchor that contains a comment is refused;
# 7. a mutation that changes only a comment, or only trailing blanks and empty lines, is refused;
# 8. a mutant killed by the program's duration guard (the mechanism of the real programs, sim/test/duration_guard.h, 1 s
#    of processor time in this toy; its line, exit 1) is reported as killed by it, and counted apart; a mutant killed by
#    a check is not.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
J="$T/firmware"
mkdir -p "$J/include" "$J/components/toy" "$J/sim/test"
cp "$HERE/mutants.sh" "$J/sim/test/mutants.sh"
cp "$HERE/duration_guard.h" "$J/sim/test/duration_guard.h"
: > "$J/sim/test/mutations_std.txt"
cat > "$J/sim/test/programs.sh" <<'EOF'
program_sources() {
    LINKS=()
    case $2 in
        test_toy) SOURCES=("$1/components/toy/toy.c" "$1/sim/test/test_toy.c") ;;
        *) return 1 ;;
    esac
}
program_includes() { INCLUDES=(-I"$1/include"); }
program_args() { ARGS=(); }
EOF
cat > "$J/sim/test/test_toy.c" <<'EOF'
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#undef GUARD_S
#define GUARD_S 1
#include "duration_guard.h"
int one(void);
int x(void);
int two(void);
int three(void);
int main(void)
{
    duration_guard_arm();
    if (one() == 1 && x() == 1 && two() == 1 && three() == 1) return 0;
    printf("  FAILURE toy: one=%d x=%d two=%d three=%d (1 expected)\n", one(), x(), two(), three());
    return 1;
}
EOF

# two() carries the same two lines as one(); three() fits on one line; BASE is outside any function
source_before() {
    cat > "$J/components/toy/toy.c" <<'EOF'
#define BASE 1
int one(void);
int x(void);
int two(void);
int three(void);
int one(void)
{
    int a = 1;    /* comment before */
    return a;
}
int x(void)
{
    int v = 0, w;
    w = 0;
    v = 1;
    w = 0;        /* a comment between the two lines */
    v = 1;
    return v + w;
}
int two(void)
{
    int a = 1;
    return a;
}
int three(void) { return BASE; }
EOF
}

source_after() {
    cat > "$J/components/toy/toy.c" <<'EOF'
#define BASE 1
int one(void);
int x(void);
int two(void);
int three(void);
int one(void)
{
    int a = 1;              /* comment rewritten, aligned elsewhere */
    /* a two-line comment,
       inserted between the two lines of the anchor */
    return a;   // and another, at the end of the line
}
int x(void)
{
    int v = 0, w;
    w = 0;
    v = 1;
    w = 0;        /* a comment between the two lines */
    v = 1;
    return v + w;
}
int two(void)
{
    int a = 1;
    return a;
}
int three(void) { return BASE; }
EOF
}

# play <expected: 0 or 1> <pattern expected in the output> <description>: runs the copy on the toy's mutations.txt
failures=0
play() {
    local st=0
    # traces, page, version, protocol: the toy program reads none of them (program_args gives it zero)
    MUTANTS_PROCS=1 bash "$J/sim/test/mutants.sh" "$T" "$T" "$T" "$T" > "$T/out" 2>&1 || st=$?
    if [ "$st" -eq "$1" ] && grep -qF -- "$2" "$T/out"; then
        echo "   $3: '$2'"
    else
        echo "   FAILURE $3: exit $st (expected $1), '$2' expected in:"
        sed 's/^/      /' "$T/out"
        failures=$((failures + 1))
    fi
}

# mute <function or empty> <original> <mutated>: a block of one code line in mutations.txt
mute() {
    { echo "@ test_toy | components/toy/toy.c${1:+ | $1}"
      echo "= a mutation of the toy"
      printf -- '- %s\n' "$2"
      printf -- '+ %s\n' "$3"; } > "$J/sim/test/mutations.txt"
}

cat > "$J/sim/test/mutations.txt" <<'EOF'
@ test_toy | components/toy/toy.c | one
= two code lines, comments around and between them
-     int a = 1;
-     return a;
+     int a = 1;
+     return a + 1;
EOF
source_before
play 0 "one=2 x=1 two=1 three=1" "1. the source before: the anchor found in one, the mutant killed"
source_after
play 0 "one=2 x=1 two=1 three=1" "1. the comments changed: the same anchor found in one, the mutant killed"

sed -i 's/toy\.c | one$/toy.c | two/' "$J/sim/test/mutations.txt"
play 0 "one=1 x=1 two=2 three=1" "2. the same text, present in one and two, named in two: two mutated, one intact"
sed -i 's/toy\.c | two$/toy.c/' "$J/sim/test/mutations.txt"
play 1 "the original text appears 2 times in the file (1 required)" "2. the same text without a function: refused"

cat > "$J/sim/test/mutations.txt" <<'EOF'
@ test_toy | components/toy/toy.c | x
= two lines that only a comment told apart from their twins: once in the text, twice in the code
-     w = 0;
-     v = 1;
+     w = 0;
+     v = 2;
EOF
play 1 "the original text appears 2 times in the function x (1 required)" "3. an ambiguous anchor in its function: refused"

mute four "    int a = 1;" "    int a = 2;"
play 1 "unknown function: four" "4. a function unknown to the file: refused"
mute "" "    return v + w;" "    return v;"
play 1 "the original text is in the function x, which the block must name" "4. an anchor inside a function, without naming it: refused"

mute "" "#define BASE 1" "#define BASE 2"
play 0 "one=1 x=1 two=1 three=2" "5. outside any function (a macro), without a function: found in the file, the mutant killed"
mute three "int three(void) { return BASE; }" "int three(void) { return BASE + 1; }"
play 0 "one=1 x=1 two=1 three=2" "5. a one-line function: the anchor found, the mutant killed"
cat > "$J/sim/test/mutations.txt" <<'EOF'
@ test_toy | components/toy/toy.c | one
= an anchor that overflows the closing brace of its function
-     return a;
- }
- int x(void)
+     return a + 1;
+ }
+ int x(void)
EOF
play 1 "the original text appears 0 times in the function one (1 required)" "5. an anchor that overflows its function: refused"

mute x "    w = 0;        /* a comment between the two lines */" "    w = 1;        /* a comment between the two lines */"
play 1 "the original or mutated text contains a comment" "6. an anchor that contains a comment: refused"
mute one "    return a;" "    return a; // mutated"
play 1 "the original or mutated text contains a comment" "7. a mutated text that only adds a comment: refused"

cat > "$J/sim/test/mutations.txt" <<'EOF'
@ test_toy | components/toy/toy.c | one
= only trailing blanks and an empty line change
-     return a;
+     return a;   
+
EOF
play 1 "the mutated text does not change the code" "7. a mutated text that only adds trailing blanks and an empty line: refused"

mute one "    return a;" "    while (a) {} return a;"
play 0 "killed   #1 test_toy by the duration guard" "8. a mutant that never returns: killed by the duration guard, reported as such"
play 0 "killed: 1 (of which 1 by the duration guard)" "8. the count of those killed by the guard"
mute one "    return a;" "    return a + 1;"
play 0 "killed   #1 test_toy, 1 failure(s)" "8. a mutant killed by a check: without the guard"
play 0 "killed: 1 (of which 0 by the duration guard)" "8. the count, without the guard"

[ "$failures" -eq 0 ] || { echo "test_mutants: $failures failure(s)"; exit 1; }
echo "test_mutants: mutants are located on the code only, in the named function"
