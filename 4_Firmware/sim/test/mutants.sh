#!/usr/bin/env bash
# The mutation run of the 4_Firmware/ suite: each block of sim/test/mutations.txt, then sim/test/mutations_std.txt, is
# a mutant of the firmware or of the bench, which must be killed by the program it names. Run by 4_Firmware/run.sh
# (CI job `firmware`); its anchoring rules are held by sim/test/test_mutants.sh.
#
# For each block: copy 4_Firmware/ (include/, sim/, components/) into a temporary directory, replace there the original
# text (which must appear there exactly once: in its function, or in the whole file for a block without a function,
# rules below) with the mutated text, compile the sources of programs.sh (the same as run.sh, LINKS included) with the
# options of run.sh, -Werror included, but at -O0 (over the whole list, the same mutants are killed as at -O2), and run
# the named program with the arguments of programs.sh (program_args) under the root of the mutated copy (test_std reads
# sim/test/findings_std.txt there, which a mutation may target).
# `bash mutants.sh <traces> <page> <version> <protocol>`: the four files read outside the copy, which run.sh declares
# (TRACES, PAGE, VERSION, PROTOCOL); 4_Firmware/ is the directory two levels above this script.
# The mutant must be KILLED: the program exits with 1 (a check fails). A mutation that does not apply at exactly one
# place, a mutant that does not compile, a mutant that survives, or that dies otherwise (signal, timeout), make this
# script fail. Requirements: gcc, bash, coreutils, awk. Nothing is written into the repository.
#
# The duration guard: a program that has one (GUARD_S, sim/test/duration_guard.h) writes its line "FAILURE: the program
# does not finish in <n> s (endless loop)" and exits with 1 when it has consumed <n> s of processor time: a loaded
# machine slows a program without making it loop, and the verdict does not depend on the load. A mutant that dies of it
# is "killed … by the duration guard", counted apart in the total: it does not return, or it slowed its program down
# more than 10 times, because the guard is raised here (GUARD_O0, -DGUARD_S) to at least 10 times the duration of the
# slowest honest program at -O0 under the load of this script; a smaller slowdown is never counted as killed. A program
# without a guard, or blocked without consuming processor time, is stopped by `timeout` (TIMEOUT_S), which counts real
# time: refused.
#
# The code only: in a .c or .h file, a comment does nothing, so it must neither find nor lose an anchor. The targeted
# file of the copy is replaced by its code only — each comment removed with the blanks before it (one blank stays if it
# separated two pieces of code, the indentation stays), then trailing blanks and empty lines removed; strings and
# characters are read as the compiler reads them. The original text and the mutated text are read the same way; the
# original must appear exactly once in this code, and the mutation is applied to this code. Neither the original nor
# the mutated text may contain a comment (refusal), and the mutated text must change the code (refusal otherwise). The
# other files (sim/test/findings_std.txt) are taken as they are.
# `bash mutants.sh --code <file>` writes the code only of a file: an anchor is written against it.
#
# The function: a block is written `@ <program> | <file> | <function>`, the function being the name of its definition
# in the code (a signature changes less than a comment). It is named only in a .c or a .h.
# Functions are found on the code only, by the convention of the repository:
#   - a definition starts in column 0 with an identifier, and the name is the identifier before the first `(` of the
#     line (`__attribute__((…))` skipped); a line with a `=` before this `(` is not one (a table, an initialised
#     variable);
#   - its opening brace is on the definition line or on a later one, before any line ending with `;` (a prototype) and
#     before any other line in column 0;
#   - a one-line function (`static inline … { … }` of sim/lens_sim.h) opens and closes on the definition line, which
#     ends with `}`; otherwise the body ends at the first line that starts with `}` in column 0.
# The function covers its definition line up to this closing brace, and the original text must appear exactly once in
# this range, without overflowing it: an anchor that overflows the closing brace is not found there. A function unknown
# to the file, or defined several times, is refused.
# Without a function (a table, a macro, a file-scope variable, a data file): the original must appear exactly once in
# the code of the whole file, and must not start inside a function (otherwise the block is refused: it must name it).
# In a data file, nothing is removed as a comment (above).
# `bash mutants.sh --functions <file>` writes the functions found: name, first and last line of the code only.
#
# Mutants are independent: MUTANTS_PROCS (an integer >= 1, `nproc` by default) of them run at a time, each in its own
# copy, which it deletes when it finishes. Each writes its output and its outcome (killed or refused) into files at its
# rank; once all are finished, the outputs are written in block order and the outcomes counted.
# A mutant that returns no outcome (the run itself failed) is counted as refused.
set -euo pipefail
F2=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
LISTS=("$F2/sim/test/mutations.txt" "$F2/sim/test/mutations_std.txt")
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
# The duration guard of the programs that have one (GUARD_S), raised at -O0, in seconds of processor time: at least 10
# times the duration of the slowest honest program a mutant targets, at -O0 and under the load of this script
# (7_Docs/SUITES.md, the measurement).
GUARD_O0=180
# The limit of `timeout`, in seconds of real time: a mutant that gets more than a sixth of a processor reaches its guard
# (GUARD_O0 of processor time) before it, killed and not refused; at a sixth the two deadlines coincide
# (7_Docs/SUITES.md, the arithmetic).
TIMEOUT_S=$((GUARD_O0 * 6))
CFLAGS=(-std=c11 -Wall -Wextra -Wpedantic -Werror -O0 -DGUARD_S=$GUARD_O0)
# The line a program's duration guard writes: a mutant that exits with 1 with it is killed by the guard (an endless
# loop), not by a check; it is reported as such and counted apart.
GUARD_LINE="FAILURE: the program does not finish in [0-9]* s (endless loop)"

# The code only: stdin -> stdout, exits with 3 if a comment was removed (rule at the top of this file).
CODE_ONLY="$OUT/code_only"
gcc -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -x c - -o "$CODE_ONLY" <<'END_C'
#include <stdio.h>
#include <stdlib.h>

static char *o;
static size_t n, cap, bol;   /* bol: start of the current line in o */

static void put(int c)
{
    if (n == cap) {
        cap = cap ? 2 * cap : 65536;
        o = realloc(o, cap);
        if (!o) exit(2);
    }
    o[n++] = (char)c;
    if (c == '\n') bol = n;
}

/* A removed comment: the blanks before it on the line go too, except the indentation of a line that so far holds only
 * blanks; one blank if it separates two pieces of code (the compiler reads a comment as a blank). */
static void drop_comment(void)
{
    size_t k = n;
    while (k > bol && (o[k - 1] == ' ' || o[k - 1] == '\t')) k--;
    if (k > bol) { n = k; put(' '); }
}

int main(void)
{
    int c, d, seen = 0, after = 0;   /* after: the blanks that follow a comment are skipped */
    size_t i = 0, first = 1;
    while ((c = getchar()) != EOF) {
        if (after && (c == ' ' || c == '\t')) continue;
        after = 0;
        if (c == '"' || c == '\'') {
            int q = c;
            put(c);
            while ((c = getchar()) != EOF) {
                put(c);
                if (c == '\\') { if ((c = getchar()) == EOF) break; put(c); }
                else if (c == q || c == '\n') break;
            }
            continue;
        }
        if (c == '/') {
            d = getchar();
            if (d == '*') {
                int p = 0;
                while ((c = getchar()) != EOF && !(p == '*' && c == '/')) p = c;
                seen = 1; drop_comment(); after = 1;
                continue;
            }
            if (d == '/') {
                while ((c = getchar()) != EOF && c != '\n')
                    if (c == '\\' && (c = getchar()) == EOF) break;
                seen = 1; drop_comment();
                if (c == '\n') put('\n');
                continue;
            }
            put('/');
            if (d != EOF) ungetc(d, stdin);
            continue;
        }
        put(c);
    }
    while (i < n) {   /* trailing blanks and empty lines removed */
        size_t j = i, f;
        while (j < n && o[j] != '\n') j++;
        f = j;
        while (f > i && (o[f - 1] == ' ' || o[f - 1] == '\t' || o[f - 1] == '\r')) f--;
        if (f > i) {
            if (!first) putchar('\n');
            fwrite(o + i, 1, f - i, stdout);
            first = 0;
        }
        i = j + 1;
    }
    if (!first) putchar('\n');
    return seen ? 3 : 0;
}
END_C

# The functions of the code only (stdin): one line "name first last" per definition (rules at the top of this file).
FUNCTIONS='
{ L[NR] = $0 }
END {
    for (i = 1; i <= NR; i++) {
        l = L[i]
        gsub(/__attribute__[ \t]*\(\([^()]*(\([^()]*\)[^()]*)*\)\)/, "", l)
        if (l !~ /^[A-Za-z_]/) continue
        p = index(l, "(")
        if (p == 0) continue
        head = substr(l, 1, p - 1)
        if (head ~ /=/) continue
        sub(/[ \t]+$/, "", head)
        if (!match(head, /[A-Za-z_][A-Za-z0-9_]*$/)) continue
        name = substr(head, RSTART, RLENGTH)
        o = 0
        for (j = i; j <= NR; j++) {
            if (j > i && L[j] ~ /^[A-Za-z_#}]/) break
            if (L[j] ~ /\{/) { o = j; break }
            if (L[j] ~ /;[ \t]*$/) break
        }
        if (!o) continue
        if (o == i && L[i] ~ /\}[ \t]*$/) { print name, i, i; continue }
        for (k = o + 1; k <= NR && L[k] !~ /^\}/; k++) ;
        if (k > NR) continue
        print name, i, k
        i = k
    }
}'

case "${1:-}" in
    --code|--functions)
        [ $# -eq 2 ] && [ -f "$2" ] || { echo "usage: mutants.sh --code|--functions <file>" >&2; exit 2; }
        if [ "$1" = "--code" ]; then
            "$CODE_ONLY" < "$2" || [ $? -eq 3 ]
        else
            { "$CODE_ONLY" < "$2" || [ $? -eq 3 ]; } | awk "$FUNCTIONS"
        fi
        exit 0 ;;
esac

[ $# -eq 4 ] || { echo "usage: mutants.sh <traces> <page> <version> <protocol> | --code|--functions <file>" >&2; exit 2; }
TRACES=$1 PAGE=$2 VERSION=$3 PROTOCOL=$4
. "$F2/sim/test/programs.sh"
PROCS=${MUTANTS_PROCS:-$(nproc)}
case "$PROCS" in
    ""|*[!0-9]*|0*) echo "MUTANTS_PROCS must be an integer >= 1 (got: $PROCS)" >&2; exit 2 ;;
esac

total=0     # mutants scheduled (the rank #n of each line)
ranks=0     # lines of the log: a mutant or a refusal while reading, in block order
active=0    # mutants running

# Outcome of a rank: $OUT/r<rank>.out (its output), $OUT/r<rank>.st (killed or refused).
# $1 rank, $2 outcome, $3 message: a refusal found while reading the lists.
note() {
    printf '%s\n' "$3" > "$OUT/r$1.out"
    echo "$2" > "$OUT/r$1.st"
}

# Run in a subprocess, output in $OUT/r<rank>.out.
# $1 rank, $2 mutant number, $3 program, $4 file (relative to 4_Firmware/), $5 function (empty: none),
# $6 why, $7 original, $8 mutated
play() {
    local rank=$1 num=$2 prog=$3 file=$4 func=$5 why=$6 before=$7 after=$8
    local dir="$OUT/m$((num - 1))" st="$OUT/r$rank.st" content rest n status rc rc2 where=""
    local -a fns=()
    local name first last k
    rm -rf "$dir"
    mkdir -p "$dir"
    cp -r "$F2/include" "$F2/sim" "$F2/components" "$dir/"
    if ! program_sources "$dir" "$prog"; then
        echo "   REFUSED  #$num program unknown to programs.sh: $prog"; echo refused > "$st"; return
    fi
    program_includes "$dir"
    program_args "$dir" "$prog"
    if [ ! -f "$dir/$file" ]; then
        echo "   REFUSED  #$num $file: file missing"; echo refused > "$st"; return
    fi
    case "$file" in
        *.c|*.h)
            rc=0; "$CODE_ONLY" < "$F2/$file" > "$dir/$file" || rc=$?
            if [ "$rc" -ne 0 ] && [ "$rc" -ne 3 ]; then
                echo "   REFUSED  #$num $file: its code only could not be read"; echo refused > "$st"; return
            fi
            rc=0; before=$(printf '%s' "$before" | "$CODE_ONLY") || rc=$?
            rc2=0; after=$(printf '%s' "$after" | "$CODE_ONLY") || rc2=$?
            if [ "$rc" -ne 0 ] || [ "$rc2" -ne 0 ]; then
                echo "   REFUSED  #$num $file: the original or mutated text contains a comment, which is not code — $why"
                echo refused > "$st"; return
            fi
            if [ "$before" = "$after" ]; then
                echo "   REFUSED  #$num $file: the mutated text does not change the code — $why"
                echo refused > "$st"; return
            fi
            if [ -z "$before" ]; then
                echo "   REFUSED  #$num $file: the original text has no code — $why"
                echo refused > "$st"; return
            fi
            mapfile -t fns < <(awk "$FUNCTIONS" "$dir/$file") ;;
        *)
            if [ -n "$func" ]; then
                echo "   REFUSED  #$num $file: a function is named only in a .c or a .h ($func) — $why"
                echo refused > "$st"; return
            fi ;;
    esac
    if [ -n "$func" ]; then
        # the range of the function: from its definition line to its closing brace (rules at the top of this file)
        n=0
        for k in "${fns[@]}"; do
            read -r name first last <<< "$k"
            [ "$name" = "$func" ] && { n=$((n + 1)); where="$first $last"; }
        done
        if [ "$n" -ne 1 ]; then
            if [ "$n" -eq 0 ]; then
                echo "   REFUSED  #$num $file: unknown function: $func — $why"
            else
                echo "   REFUSED  #$num $file: the function $func is defined $n times — $why"
            fi
            echo refused > "$st"; return
        fi
        read -r first last <<< "$where"
        content=$(sed -n "${first},${last}p" "$dir/$file")
        where="in the function $func"
    else
        content=$(<"$dir/$file")
        where="in the file"
    fi
    rest=${content//"$before"/}
    n=$(( (${#content} - ${#rest}) / ${#before} ))
    if [ "$n" -ne 1 ]; then
        echo "   REFUSED  #$num $file: the original text appears $n times $where (1 required) — $why"
        echo refused > "$st"; return
    fi
    if [ -n "$func" ]; then
        { head -n $((first - 1)) "$dir/$file"
          printf '%s\n' "${content/"$before"/"$after"}"
          tail -n +$((last + 1)) "$dir/$file"; } > "$dir/mute"
        mv "$dir/mute" "$dir/$file"
    else
        # without a function, the original must not start inside a function: it should name it
        k=$(( $(printf '%s' "${content%%"$before"*}" | wc -l) + 1 ))   # the line where it starts
        for name in "${fns[@]}"; do
            read -r name first last <<< "$name"
            if [ "$k" -ge "$first" ] && [ "$k" -le "$last" ]; then
                echo "   REFUSED  #$num $file: the original text is in the function $name, which the block must name — $why"
                echo refused > "$st"; return
            fi
        done
        printf '%s\n' "${content/"$before"/"$after"}" > "$dir/$file"
    fi
    if ! gcc "${CFLAGS[@]}" "${INCLUDES[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$dir/$prog" 2> "$dir/cc.log"; then
        echo "   REFUSED  #$num $file: the mutant does not compile — $why"
        sed 's/^/          /' "$dir/cc.log" | head -n 5
        echo refused > "$st"; return
    fi
    status=0
    timeout "$TIMEOUT_S" "$dir/$prog" "${ARGS[@]}" > "$dir/run.log" 2>&1 || status=$?
    if [ "$status" -eq 1 ] && grep -aq "$GUARD_LINE" "$dir/run.log"; then
        echo "   killed   #$num $prog by the duration guard, $(grep -ac FAILURE "$dir/run.log") failure(s), the first 20:"
        grep -a FAILURE "$dir/run.log" | sed "s|^ *FAILURE $dir/sim/test/|          |" | cut -c 1-150 | awk 'NR <= 20'
        echo guard > "$st"
    elif [ "$status" -eq 1 ]; then
        echo "   killed   #$num $prog, $(grep -ac FAILURE "$dir/run.log") failure(s):"
        grep -a FAILURE "$dir/run.log" | sed "s|^ *FAILURE $dir/sim/test/|          |" | cut -c 1-150
        echo killed > "$st"
    elif [ "$status" -eq 0 ]; then
        echo "   SURVIVES #$num $file — $why"
        echo refused > "$st"
    else
        echo "   REFUSED  #$num $prog exits with $status (neither green nor a failed check) — $why"
        echo refused > "$st"
    fi
}

# Schedules a mutant (arguments of play after the rank and the number), MUTANTS_PROCS at most at a time.
launch() {
    while [ "$active" -ge "$PROCS" ]; do
        wait -n || true
        active=$((active - 1))
    done
    total=$((total + 1))
    ( play "$ranks" "$total" "$@"; rm -rf "$OUT/m$((total - 1))" ) > "$OUT/r$ranks.out" 2>&1 < /dev/null &
    active=$((active + 1))
    ranks=$((ranks + 1))
}

prog="" file="" func="" why="" before="" after="" in_block=0
end_block() {
    if [ "$in_block" -eq 1 ]; then
        if [ -z "$prog" ] || [ -z "$before" ]; then
            note "$ranks" refused "   REFUSED  incomplete block (@ and - required): $why"; ranks=$((ranks + 1))
        else
            launch "$prog" "$file" "$func" "$why" "$before" "$after"
        fi
    fi
    prog="" file="" func="" why="" before="" after="" in_block=0
}

for LIST in "${LISTS[@]}"; do
while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in
        "#"*) [ "$in_block" -eq 0 ] && continue ;;
    esac
    if [ -z "$line" ]; then end_block; continue; fi
    in_block=1
    case "$line" in
        "@ "*)
            # @ <program> | <file> [| <function>]
            prog=${line#@ }; prog=${prog%%|*}; prog=${prog%% }
            file=${line#*| }; func=""
            case "$file" in
                *" | "*) func=${file#*" | "}; file=${file%%" | "*} ;;
            esac ;;
        "= "*) why=${line#= } ;;
        "- "*) before=${before:+$before$'\n'}${line#- } ;;
        "-") before=${before:+$before$'\n'} ;;
        "+ "*) after=${after:+$after$'\n'}${line#+ } ;;
        "+") after=${after:+$after$'\n'} ;;
        *) note "$ranks" refused "   REFUSED  unexpected line: $line"; ranks=$((ranks + 1)) ;;
    esac
done < "$LIST"
end_block
done

wait
killed=0
guarded=0
refused=0
for ((r = 0; r < ranks; r++)); do
    [ -f "$OUT/r$r.out" ] && cat "$OUT/r$r.out"
    case $(cat "$OUT/r$r.st" 2>/dev/null || true) in
        killed) killed=$((killed + 1)) ;;
        guard) killed=$((killed + 1)); guarded=$((guarded + 1)) ;;
        refused) refused=$((refused + 1)) ;;
        *) echo "   REFUSED  line $r of the log: the mutant's run returned no outcome"; refused=$((refused + 1)) ;;
    esac
done
echo "mutants: $total, killed: $killed (of which $guarded by the duration guard), refused or surviving: $refused"
[ "$total" -gt 0 ] && [ "$refused" -eq 0 ] && [ "$killed" -eq "$total" ]
