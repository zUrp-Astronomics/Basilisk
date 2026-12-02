#!/usr/bin/env bash
# The entry script of the 4_Firmware/ fuzzing bench (README.md beside it): outside the suite (CLAUDE.md § Test) and
# the CI (ci.yml); no script of the suite calls it or reads this directory.
#
#   fuzz.sh build <out>                           the eleven harnesses, compiled into <out> as the suite compiles them
#                                                 (-std=c11 -Wall -Wextra -Wpedantic -Werror -O2) with the sanitizers
#                                                 of run.sh (SAN), their sources read from sim/test/programs.sh
#   fuzz.sh campaign <out> <target> <seed> <n>    n cases drawn from the seed; each first failure of a check is
#                                                 reduced and stored under cases/<target>/, named after its property
#   fuzz.sh enum <out> [<procs>]                  the enumerations: sht40 (the 131072 words), journal (each function,
#                                                 each field at its limit), climate (the 175 million pairs, in
#                                                 slices over <procs> processes, nproc by default)
#   fuzz.sh replay <out> <case>                   one stored case, replayed; its target is the name of its directory
#   fuzz.sh reduce <out> <case> <reduced>         one case reduced as long as the same check fails
#   fuzz.sh replay-all <out>                      each stored case replayed twice, the two outputs compared byte for
#                                                 byte, and the expected verdict (carried by its name) checked: a
#                                                 `pass-…` name, a case kept as a regression where the code holds,
#                                                 expects `VERDICT pass`
#   fuzz.sh bite <out> [<harness> [<no.>…]]       each fault of faults.txt (format at its top; only those of this
#                                                 harness, only these numbers among them, if given) injected into a
#                                                 temporary copy of 4_Firmware/, its harness recompiled and run: the
#                                                 targeted oracle must bite; BITE_JOBS faults at a time (default nproc)
#   fuzz.sh libfuzzer <out> <target> <s> [<g>]    a byte target (rx, lens_rx, bench, line) under libFuzzer, s seconds
#                                                 at most (-max_total_time, set before launching; g: its -seed, 1 by
#                                                 default), from the generator's seeds and the target's stored cases
#                                                 (cases/; none for line); each finding replayed twice by the gcc
#                                                 driver, reduced and printed in hexadecimal; the coverage of the seeds
#                                                 alone and of the final corpus compared. It needs clang (CLANG),
#                                                 libFuzzer and, to read the coverage, llvm-symbolizer in the PATH
#
# <out> is a directory outside the repository (the repository receives nothing but cases/). Paths start from this
# script: it runs from any directory. Outside sim/fuzz/, it reads the firmware sources and their list,
# sim/test/programs.sh, under the root of 4_Firmware/, set below.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
F2=$(cd "$HERE/../.." && pwd)    # the root of 4_Firmware/: the sources the harnesses compile
CASES="$HERE/cases"
TARGETS=(rx lens_rx bench sht40 journal climate rtc session host command line)
TARGETS_LF=(rx lens_rx bench line)                         # the byte targets, under libFuzzer; not the scenario ones
CFLAGS=(-std=c11 -Wall -Wextra -Wpedantic -Werror -O2)
SAN=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)   # run.sh, without GUARD_S
# clang, under libFuzzer: warnings printed without stopping (the suite and its options belong to gcc); the sanitizers
# of SAN, plus fuzzer.
LF_CFLAGS=(-std=c11 -Wall -Wextra -Wpedantic -O1 -g -DFZ_LIBFUZZER -fsanitize=fuzzer,address,undefined
           -fno-sanitize-recover=all -fno-omit-frame-pointer)
SEEDS=1000                                                 # the generator's cases (seed 1) given to libFuzzer

usage() {
    sed -n '5,29p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
    exit 2
}

# compile_harness <root> <target> <out> [options…]: fuzz_<target> under <out>.
compile_harness() {
    local root=$1 target=$2 out=$3
    shift 3
    (
        . "$root/sim/test/programs.sh"
        program_includes "$root"
        program_sources "$root" "fuzz_$target"
        gcc "${CFLAGS[@]}" "${SAN[@]}" "$@" "${INCLUDES[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$out/fuzz_$target"
    )
}

# lf_compile <root> <target> <out>: lf_<target> under <out>, the same target under libFuzzer (fuzz.c, FZ_LIBFUZZER).
lf_compile() {
    local root=$1 target=$2 out=$3
    (
        . "$root/sim/test/programs.sh"
        program_includes "$root"
        program_sources "$root" "fuzz_$target"
        "${CLANG:-clang}" "${LF_CFLAGS[@]}" "${INCLUDES[@]}" "${SOURCES[@]}" "${LINKS[@]}" -o "$out/lf_$target"
    )
}

build() {
    mkdir -p "$1"
    gcc --version | head -n 1
    for c in "${TARGETS[@]}"; do
        compile_harness "$F2" "$c" "$1"
        echo "   fuzz_$c"
    done
}

# The target of a stored case: the name of its directory (cases/<target>/<property>-….bin).
target_of() { basename "$(dirname "$1")"; }

replay_all() {
    local out=$1 n=0 wrong=0 case_file target name expected pattern
    while IFS= read -r case_file; do
        target=$(target_of "$case_file")
        n=$((n + 1))
        "$out/fuzz_$target" replay "$case_file" > "$out/replay1.txt" 2>&1 || true
        "$out/fuzz_$target" replay "$case_file" > "$out/replay2.txt" 2>&1 || true
        name=$(basename "$case_file" .bin)
        case $name in
            pass-*) expected=pass ;;          # a case kept as a regression, where the code holds (README.md)
            *) expected=$(echo "$name" | cut -d- -f1-2 | tr '-' ' ') ;;
        esac
        case $expected in                       # the process dies: the sanitizer report, the guard line
            pass) pattern='^VERDICT pass$' ;;
            'P1 sanitizer') pattern='runtime error|ERROR: AddressSanitizer' ;;
            'P2 guard') pattern='^FAILURE P2 guard: ' ;;
            *) pattern="^VERDICT FAILURE $expected " ;;
        esac
        if ! cmp -s "$out/replay1.txt" "$out/replay2.txt"; then
            echo "   FAILURE: ${case_file#"$HERE/"}: two replays, two outputs"
            wrong=$((wrong + 1))
        elif ! grep -qE "$pattern" "$out/replay1.txt"; then
            echo "   FAILURE: ${case_file#"$HERE/"}: the verdict is no longer '$expected' ($(grep '^VERDICT' "$out/replay1.txt" || echo 'none'))"
            wrong=$((wrong + 1))
        else
            echo "   ${case_file#"$HERE/"}: two identical outputs ($(wc -c < "$out/replay1.txt") bytes), $(grep -m1 -E "$pattern" "$out/replay1.txt" | cut -c1-60)"
        fi
    done < <(find "$CASES" -name '*.bin' | sort)
    echo "SUMMARY replay: $n cases, $wrong mismatch(es)"
    [ "$wrong" = 0 ]
}

enum() {
    local out=$1 procs=${2:-$(nproc)} t0 from a step k
    "$out/fuzz_sht40" words
    "$out/fuzz_journal" enum
    t0=$(date +%s)
    step=$(( (17501 + procs - 1) / procs ))
    for ((k = 0; k < procs; k++)); do
        from=$(( -4500 + k * step ))
        a=$(( from + step - 1 ))
        [ "$a" -gt 13000 ] && a=13000
        [ "$from" -gt 13000 ] && break
        "$out/fuzz_climate" pairs "$from" "$a" > "$out/climate_$k.txt" 2>&1 &
    done
    wait
    cat "$out"/climate_*.txt
    echo "SUMMARY climate: $procs processes, $(( $(date +%s) - t0 )) s wall-clock"
    ! grep -q '^FAILURE' "$out"/climate_*.txt
}

# one_fault <copy> <k> <prog> <file> <guard> <command> <expected> <file:orig:repl>…: fault k injected into its copy of
# 4_Firmware/, its harness compiled and run; what it prints goes to <copy>/k.txt, whose last line says whether it bites
# (YES) or not (NO).
one_fault() {
    local copy=$1/$2 k=$2 prog=$3 file=$4 guard=$5 command=$6 expected=$7 i f o r
    shift 7
    mkdir -p "$copy/f2" "$copy/cases" "$copy/bin"
    cp -r "$F2/components" "$F2/include" "$F2/sim" "$copy/f2/"
    {
        echo "== fault $k: $prog, $file, expected '$expected'"
        for i in "$@"; do
            f=${i%%$'\x1f'*}; o=${i#*$'\x1f'}; r=${o#*$'\x1f'}; o=${o%%$'\x1f'*}
            if [ "$(grep -cF -- "$o" "$copy/f2/$f")" != 1 ]; then
                echo "   '$o' is not exactly once in $f"
                echo "NO"
                return
            fi
            ORIG="$o" REPL="$r" perl -0pi -e 's/\Q$ENV{ORIG}\E/$ENV{REPL}/' "$copy/f2/$f"
            diff -U0 --label "a/4_Firmware/$f" --label "b/4_Firmware/$f" "$F2/$f" "$copy/f2/$f" | sed 's/^/   /' || true
        done
        if ! compile_harness "$copy/f2" "${prog#fuzz_}" "$copy/bin" -DFZ_GUARD_S="$guard" 2> "$copy/cc.log"; then
            echo "   the faulty copy does not compile:"
            sed 's/^/      /' "$copy/cc.log" | head -n 5
            echo "NO"
            return
        fi
        # shellcheck disable=SC2086
        if [ "${command%% *}" = campaign ]; then
            "$copy/bin/$prog" $command "$copy/cases" > "$copy/out.txt" 2>&1 || true
        else
            "$copy/bin/$prog" $command > "$copy/out.txt" 2>&1 || true
        fi
        if grep -aqF -- "$expected" "$copy/out.txt"; then
            echo "   BITES: $(grep -a -m1 -F -- "$expected" "$copy/out.txt" | cut -c1-220)"
            echo "YES"
        else
            echo "   DOES NOT BITE ($prog $command):"
            tail -n 4 "$copy/out.txt" | sed 's/^/      /'
            echo "NO"
        fi
    } > "$copy.txt" 2>&1
    rm -rf "$copy"
}

# bite <out> [<harness> [<no.>…]]: the blocks of faults.txt (format at the top of that file), BITE_JOBS at a time (nproc
# by default), each in its own copy; the reports printed in file order.
bite() {
    local only=${2:-} copy block=0 ok=0 guard head prog expected file command orig line ex_f='' ex_o='' k
    local -a nums=("${@:3}") played=()
    local jobs=${BITE_JOBS:-$(nproc)} active=0
    local -a EX=()
    copy=$(mktemp -d)
    trap 'rm -rf "$copy"' RETURN
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
            '@ '*) head=${line#@ }; EX=() ;;
            '= '*) ex_f=${line#= } ;;
            '-- '*) ex_o=${line#-- } ;;
            '++ '*) EX+=("$ex_f"$'\x1f'"$ex_o"$'\x1f'"${line#++ }") ;;
            '- '*) orig=${line#- } ;;
            '+ '*)
                read -r prog file command <<< "${head%%|*}"
                expected=${head#*|}
                expected=${expected# }
                if [ -n "$only" ] && [ "$prog" != "$only" ]; then EX=(); continue; fi
                block=$((block + 1))
                if [ ${#nums[@]} -gt 0 ] && [[ " ${nums[*]} " != *" $block "* ]]; then EX=(); continue; fi
                played+=("$block")
                guard=2
                case $prog in fuzz_session|fuzz_host|fuzz_command) guard=20 ;; esac
                if [ "$active" -ge "$jobs" ]; then wait -n || true; active=$((active - 1)); fi
                one_fault "$copy" "$block" "$prog" "$file" "$guard" "$command" "$expected" "${EX[@]}" \
                    "$file"$'\x1f'"$orig"$'\x1f'"${line#+ }" &
                active=$((active + 1))
                EX=()
                ;;
        esac
    done < "$HERE/faults.txt"
    wait
    for k in "${played[@]}"; do
        sed '$d' "$copy/$k.txt"
        [ "$(tail -n 1 "$copy/$k.txt")" = YES ] && ok=$((ok + 1))
    done
    echo "SUMMARY bites: $ok of ${#played[@]} faults"
    [ "$ok" = "${#played[@]}" ]
}

# coverage <log of -print_coverage=1>: "<function> <file:line> <covered edges>/<edges>", one per function of
# components/, then "PC <file:line>" for each line of a covered function left without an edge.
coverage() {
    awk '/^U?COVERED_FUNC:/ {
             for (i = 1; i <= NF; i++) if ($i == "edges:") { e = $(i + 1); f = $(i + 2); l = $(i + 3) }
             if (l ~ /components\//) print f, l, e
         }
         /UNCOVERED_PC:/ { if ($2 ~ /components\//) print "PC", $2 }' "$1" | sed 's|[^ ]*/4_Firmware/||g' | LC_ALL=C sort -u
}

# libfuzzer <out> <target> <seconds> [<seed>]: at the top of this file; everything is written under <out>/lf-<target>/.
libfuzzer() {
    local out=$1 target=$2 duration=$3 seed=${4:-1} lf t0 dt f v n=0 repro=0
    case " ${TARGETS_LF[*]} " in
        *" $target "*) ;;
        *) echo "libfuzzer: '$target' is not a byte target (${TARGETS_LF[*]})" >&2; exit 2 ;;
    esac
    lf=$out/lf-$target
    rm -rf "$lf"
    mkdir -p "$lf/seeds" "$lf/corpus" "$lf/found"
    echo "== F4, libFuzzer on $target: $("${CLANG:-clang}" --version | head -n 1); replay: $(gcc --version | head -n 1)"
    compile_harness "$F2" "$target" "$out"
    lf_compile "$F2" "$target" "$out" 2> "$lf/clang.txt" || { cat "$lf/clang.txt"; exit 1; }
    echo "   lf_$target linked; clang warnings: $(grep -c 'warning:' "$lf/clang.txt" || true)"
    grep 'warning:' "$lf/clang.txt" | head -n 5 | sed 's/^/      /' || true
    for ((f = 0; f < SEEDS; f++)); do "$out/fuzz_$target" write 1 "$f" "$lf/seeds/g1-$f.bin"; done
    case $target in rx|lens_rx|bench) find "$CASES/$target" -name '*.bin' -exec cp {} "$lf/seeds/" \; 2> /dev/null || true ;; esac
    echo "   seeds: $(find "$lf/seeds" -type f | wc -l) cases ($SEEDS from the generator, seed 1, and the stored cases of F1)"
    t0=$(date +%s)
    (cd "$lf" && "$out/lf_$target" -max_total_time="$duration" -seed="$seed" -timeout=10 -rss_limit_mb=4096 \
        -print_final_stats=1 -artifact_prefix="$lf/found/" "$lf/corpus" "$lf/seeds") > "$lf/campaign.txt" 2>&1 || true
    dt=$(( $(date +%s) - t0 ))
    echo "-- the campaign: $dt s wall-clock (cap $duration s, -seed=$seed)"
    grep -E 'INITED|DONE|^stat::|^Done |SUMMARY libFuzzer|^FAILURE|ERROR: (AddressSanitizer|libFuzzer|LeakSanitizer)|runtime error|^SUMMARY' \
        "$lf/campaign.txt" | sed 's/^/   /' || true
    for f in "$lf"/found/*; do
        [ -e "$f" ] || continue
        n=$((n + 1))
        echo "-- finding $(basename "$f"): $(wc -c < "$f") bytes"
        "$out/fuzz_$target" replay "$f" > "$lf/r1.txt" 2>&1 || true
        "$out/fuzz_$target" replay "$f" > "$lf/r2.txt" 2>&1 || true
        v=$(grep -m1 -aE '^VERDICT|^FAILURE P2 guard|runtime error|ERROR: AddressSanitizer' "$lf/r1.txt" || echo 'no verdict')
        cmp -s "$lf/r1.txt" "$lf/r2.txt" && echo "   two gcc replays, two identical outputs: $v" ||
            echo "   two gcc replays, two different outputs: $v"
        if [ "$v" = 'VERDICT pass' ] || [ "$v" = 'no verdict' ] || ! cmp -s "$lf/r1.txt" "$lf/r2.txt"; then
            echo "   NOT REPRODUCED UNDER GCC; the libFuzzer output:"
            tail -n 40 "$lf/campaign.txt" | sed 's/^/      /'
            continue
        fi
        repro=$((repro + 1))
        "$out/fuzz_$target" reduce "$f" "$lf/reduced.bin" | sed 's/^/   /' || true
        echo "   the reduced case, in hexadecimal (xxd -r -p restores it):"
        od -An -tx1 -v "$lf/reduced.bin" | tr -d ' \n' | fold -w 128 | sed 's/^/      /'
        echo
    done
    "$out/lf_$target" -runs=0 -print_coverage=1 "$lf/seeds" > "$lf/cov-g.txt" 2>&1 || true
    "$out/lf_$target" -runs=0 -print_coverage=1 "$lf/corpus" "$lf/seeds" > "$lf/cov-f.txt" 2>&1 || true
    coverage "$lf/cov-g.txt" > "$lf/cov-g.lst"
    coverage "$lf/cov-f.txt" > "$lf/cov-f.lst"
    echo "-- the coverage (components/): seeds alone, then seeds and final corpus"
    grep -m1 INITED "$lf/cov-g.txt" | sed 's/^/   seeds: /' || true
    grep -m1 INITED "$lf/cov-f.txt" | sed 's/^/   final: /' || true
    echo "   functions where libFuzzer covered more edges (function, place, seed edges -> final):"
    LC_ALL=C join -j 1 <(awk '$1 != "PC" { print $1 "@" $2, $3 }' "$lf/cov-g.lst" | LC_ALL=C sort) \
                       <(awk '$1 != "PC" { print $1 "@" $2, $3 }' "$lf/cov-f.lst" | LC_ALL=C sort) |
        awk '{ split($2, a, "/"); split($3, b, "/"); if (b[1] + 0 > a[1] + 0) { sub("@", " ", $1); print "      " $1, $2, "->", $3 } }' |
        head -n 40 || true
    echo "   lines the seeds left without an edge and the final corpus covers:"
    LC_ALL=C comm -23 <(grep '^PC ' "$lf/cov-g.lst" || true) <(grep '^PC ' "$lf/cov-f.lst" || true) | sed 's/^PC /      /' |
        head -n 60 || true
    echo "SUMMARY F4 $target: $dt s (cap $duration s), $(grep -m1 'stat::number_of_executed_units' "$lf/campaign.txt" | awk '{print $2}') executions, $(grep -m1 'stat::average_exec_per_sec' "$lf/campaign.txt" | awk '{print $2}') per s; $n finding(s), $repro reproduced under gcc"
}

[ $# -ge 2 ] || usage
cmd=$1
out=$2
case "$cmd" in
    build) build "$out" ;;
    campaign)
        [ $# = 5 ] || usage
        mkdir -p "$CASES/$3"
        "$out/fuzz_$3" campaign "$4" "$5" "$CASES/$3"
        ;;
    enum) enum "$out" "${3:-}" ;;
    replay) [ $# = 3 ] || usage; "$out/fuzz_$(target_of "$3")" replay "$3" ;;
    reduce) [ $# = 4 ] || usage; "$out/fuzz_$(target_of "$3")" reduce "$3" "$4" ;;
    replay-all) replay_all "$out" ;;
    bite) bite "$out" "${@:3}" ;;
    libfuzzer) [ $# = 4 ] || [ $# = 5 ] || usage; libfuzzer "$out" "${@:3}" ;;
    *) usage ;;
esac
