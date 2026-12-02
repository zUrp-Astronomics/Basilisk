# The firmware's test programs and their sources, in one place. Sourced by 4_Firmware/run.sh and by
# sim/test/mutants.sh; defines program_sources, program_args and program_includes.
#
# run.sh compiles the programs from the repository, mutants.sh from a mutated copy of 4_Firmware/: both read the same
# list here, under the root they are given. A program added here is compiled the same way by both.

# program_sources <firmware root> <program>: fills SOURCES and LINKS (link options, after the sources; for test_store,
# the path of the simulated ESP-IDF, sim/idf, which only it reads); returns 1 if the program is unknown.
# test_session135, test_std, test_host135 and test_stop_goto135 are linked with --wrap: they record what the session
# does on the wire without touching the simulated PHY (sim/test/test_session135.c, sim/test/test_std.c,
# sim/test/test_host135.c, sim/test/test_stop_goto135.c). Every program that compiles the HOST layer
# (components/host/host.c) also compiles components/led/led.c (`k`, the LED ceiling) and is linked with -lm (the
# aperture: pow, lround; `z`: log), and receives the stack margins of `DEBUG` (bsk_host_stacks, bsk_host.h) and the board's sensor
# reading (bsk_sensor_read, bsk_sensor.h): test_host sets its own, the others compile sim/stacks_sim.c and
# sim/sensor_none.c (the sensor before its first reading). test_host compiles host.c through sim/test/host_seq.c, which
# includes it and adds host_seq_set to it (the last seq allocated, set by the test: its wraparound).
# test_host is also linked with --wrap on log, log2 and log10: it counts their calls on the aperture lines.
program_sources() {
    local r=$1
    local sim=("$r/components/phy/phy_common.c" "$r/sim/frame.c" "$r/sim/sources135.c" "$r/sim/lens135.c"
               "$r/sim/lens_sim_135.c" "$r/sim/phy_sim.c" "$r/sim/bench.c")
    local session=("$r/components/bench_core/bench_core.c" "$r/components/txn/txn.c"
                   "$r/components/session/session.c" "$r/components/session/lens_rx.c" "$r/components/session/still.c" "$r/components/session/motion.c" "$r/components/session/drive.c" "$r/components/session/ring.c" "$r/components/session/mark.c" "$r/components/session/cmd.c" "$r/components/session/init.c" "$r/components/session/restore.c" "$r/sim/store_sim.c" "$r/components/journal/journal.c" "$r/components/phy/phy_common.c"
                   "$r/sim/frame.c" "$r/sim/sources135.c")
    LINKS=()
    case $2 in
        test_lens135|replay|test_phy) SOURCES=("${sim[@]}" "$r/sim/test/$2.c") ;;
        test_duration_guard) SOURCES=("$r/sim/test/$2.c") ;;
        test_bench_core) SOURCES=("$r/components/bench_core/bench_core.c" "$r/sim/test/$2.c") ;;
        test_lens_std) SOURCES=("$r/sim/lens_std.c" "$r/sim/test/$2.c") ;;
        test_led) SOURCES=("$r/components/led/led.c" "$r/sim/test/$2.c") ;;
        test_sht40) SOURCES=("$r/components/sensor/sht40.c" "$r/sim/sht40_sim.c" "$r/sim/test/$2.c") ;;
        test_store) SOURCES=("$r/components/store/store.c" "$r/sim/test/$2.c")
            LINKS=(-I"$r/sim/idf") ;;
        test_journal) SOURCES=("$r/components/journal/journal.c" "$r/components/phy/phy_common.c" "$r/sim/test/jdecode.c" "$r/sim/test/$2.c") ;;
        test_host) SOURCES=("$r/sim/test/host_seq.c" "$r/components/host/lens_names.c" "$r/components/led/led.c" "$r/components/journal/journal.c"
                            "$r/components/phy/phy_common.c" "$r/sim/test/$2.c")
            LINKS=(-Wl,--wrap=log,--wrap=log2,--wrap=log10 -lm) ;;
        test_host135)
            SOURCES=("${session[@]}" "$r/sim/lens135.c" "$r/sim/lens_sim_135.c" "$r/sim/phy_sim.c" "$r/components/host/host.c"
                     "$r/components/host/lens_names.c" "$r/components/led/led.c" "$r/sim/stacks_sim.c" "$r/sim/sensor_none.c"
                     "$r/sim/test/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send -lm) ;;
        test_session_script)
            SOURCES=("${session[@]}" "$r/components/host/host.c" "$r/components/host/lens_names.c" "$r/components/led/led.c" "$r/sim/test/phy_script.c"
                     "$r/sim/stacks_sim.c" "$r/sim/sensor_none.c" "$r/sim/test/$2.c")
            LINKS=(-lm) ;;
        test_session135)
            SOURCES=("${session[@]}" "$r/sim/lens135.c" "$r/sim/lens_sim_135.c" "$r/sim/phy_sim.c" "$r/sim/test/jdecode.c" "$r/sim/test/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send,--wrap=bsk_phy_body_cs,--wrap=bsk_phy_rail,--wrap=bsk_phy_vd,--wrap=bsk_phy_lines,--wrap=bsk_phy_poll) ;;
        test_stop_goto135)
            SOURCES=("${session[@]}" "$r/sim/lens135.c" "$r/sim/lens_sim_135.c" "$r/sim/phy_sim.c" "$r/sim/test/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send,--wrap=bsk_phy_poll) ;;
        test_std)
            SOURCES=("${session[@]}" "$r/sim/lens_std.c" "$r/sim/lens_sim_std.c" "$r/sim/phy_sim.c" "$r/components/host/host.c"
                     "$r/components/host/lens_names.c" "$r/components/led/led.c" "$r/sim/test/jdecode.c" "$r/sim/stacks_sim.c"
                     "$r/sim/sensor_none.c" "$r/sim/test/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send,--wrap=bsk_phy_poll -lm) ;;
        # The fuzzing bench (sim/fuzz/README.md), outside the suite: neither run.sh nor mutants.sh names a fuzz_*.
        fuzz_rx) SOURCES=("$r/components/phy/phy_common.c" "$r/sim/frame.c" "$r/sim/sources135.c" "$r/sim/fuzz/fuzz.c"
                          "$r/sim/fuzz/$2.c") ;;
        fuzz_lens_rx) SOURCES=("$r/components/session/lens_rx.c" "$r/components/phy/phy_common.c" "$r/sim/frame.c" "$r/sim/sources135.c"
                              "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c") ;;
        fuzz_bench) SOURCES=("$r/components/bench_core/bench_core.c" "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send) ;;
        fuzz_sht40) SOURCES=("$r/components/sensor/sht40.c" "$r/sim/sht40_sim.c" "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-lm) ;;
        fuzz_journal) SOURCES=("$r/components/journal/journal.c" "$r/components/phy/phy_common.c" "$r/sim/fuzz/fuzz.c"
                               "$r/sim/fuzz/$2.c") ;;
        fuzz_climate)
            SOURCES=("${session[@]}" "$r/components/host/host.c" "$r/components/host/lens_names.c" "$r/components/led/led.c"
                     "$r/sim/test/phy_script.c" "$r/sim/stacks_sim.c" "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-lm) ;;
        fuzz_rtc)
            SOURCES=("${session[@]}" "$r/sim/test/phy_script.c" "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_poll) ;;
        fuzz_session)
            SOURCES=("${session[@]}" "$r/sim/lens135.c" "$r/sim/lens_sim_135.c" "$r/sim/lens_std.c" "$r/sim/lens_sim_std.c"
                     "$r/sim/phy_sim.c" "$r/sim/fuzz/rogue_lens.c" "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send,--wrap=bsk_phy_poll,--wrap=bsk_phy_rail,--wrap=bsk_phy_lines,--wrap=bsk_phy_body_cs,--wrap=bsk_txn_samyang,--wrap=bsk_txn_held_end,--wrap=session_ack,--wrap=session_ack_last,--wrap=bsk_journal_session,--wrap=bsk_store_request,--wrap=bsk_txn_ack,--wrap=bsk_store_result) ;;
        # fuzz_host and fuzz_command include fuzz_session.c (sim/fuzz/fuzz_host.c, sim/fuzz/fuzz_command.c); fuzz_host
        # compiles the HOST layer as the suite compiles it (led.c, -lm, stacks_sim.c, a sensor: top of this file).
        fuzz_host)
            SOURCES=("${session[@]}" "$r/sim/lens135.c" "$r/sim/lens_sim_135.c" "$r/sim/lens_std.c" "$r/sim/lens_sim_std.c"
                     "$r/sim/phy_sim.c" "$r/sim/fuzz/rogue_lens.c" "$r/components/host/host.c" "$r/components/host/lens_names.c"
                     "$r/components/led/led.c" "$r/sim/stacks_sim.c" "$r/sim/sensor_none.c" "$r/sim/fuzz/rogue_host.c"
                     "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send,--wrap=bsk_phy_poll,--wrap=bsk_phy_rail,--wrap=bsk_phy_lines,--wrap=bsk_phy_body_cs,--wrap=bsk_txn_samyang,--wrap=bsk_txn_held_end,--wrap=session_ack,--wrap=session_ack_last,--wrap=bsk_journal_session,--wrap=bsk_store_request,--wrap=bsk_txn_ack,--wrap=bsk_store_result,--wrap=bsk_session_command,--wrap=bsk_session_ack -lm) ;;
        # fuzz_line: HOST above a scripted session (sim/fuzz/fuzz_line.c, which also provides the sensor), compiled
        # as the suite compiles it: led.c, -lm, stacks_sim.c, the journal (journal.c, and fr_encode).
        fuzz_line)
            SOURCES=("$r/components/host/host.c" "$r/components/host/lens_names.c" "$r/components/led/led.c"
                     "$r/components/journal/journal.c" "$r/components/phy/phy_common.c" "$r/sim/stacks_sim.c"
                     "$r/sim/fuzz/rogue_host.c" "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-lm) ;;
        fuzz_command)
            SOURCES=("${session[@]}" "$r/sim/lens135.c" "$r/sim/lens_sim_135.c" "$r/sim/lens_std.c" "$r/sim/lens_sim_std.c"
                     "$r/sim/phy_sim.c" "$r/sim/fuzz/rogue_lens.c" "$r/sim/fuzz/fuzz.c" "$r/sim/fuzz/$2.c")
            LINKS=(-Wl,--wrap=bsk_phy_send,--wrap=bsk_phy_poll,--wrap=bsk_phy_rail,--wrap=bsk_phy_lines,--wrap=bsk_phy_body_cs,--wrap=bsk_txn_samyang,--wrap=bsk_txn_held_end,--wrap=session_ack,--wrap=session_ack_last,--wrap=bsk_journal_session,--wrap=bsk_store_request,--wrap=bsk_txn_ack,--wrap=bsk_store_result) ;;
        *) return 1 ;;
    esac
}

# program_args <firmware root> <program>: fills ARGS, the arguments of the program. The files read outside
# 4_Firmware/sim/test are in TRACES (the directory of the lens traces), PAGE (the bench page, whose patterns test_host
# reads), VERSION (the CMakeLists.txt that carries PROJECT_VER) and PROTOCOL (7_Docs/PROTOCOL.md, whose list of Samyang
# test_session_script reads), which the caller has set; the findings list of test_std is taken under the given root,
# which a mutation may target.
program_args() {
    case $2 in
        test_lens135|replay|test_session135) ARGS=("$TRACES") ;;
        test_host) ARGS=("$PAGE" "$VERSION") ;;
        test_session_script) ARGS=("$PROTOCOL") ;;
        test_std) ARGS=("$1/sim/test/findings_std.txt") ;;
        *) ARGS=() ;;
    esac
}

# program_includes <firmware root>: fills INCLUDES: the shared headers, the bench's, and the private headers of the PHY
# (phy_common.h) and of the sensor (sht40.h, which test_sht40 includes).
program_includes() {
    INCLUDES=(-I"$1/include" -I"$1/sim" -I"$1/components/phy" -I"$1/components/sensor")
}
