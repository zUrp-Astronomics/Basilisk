# The host suites — what they play, what they impose on whoever writes in them

[Français](SUITES.fr.md)

**Date** : 2026-10-10
**Dernière révision** : 2026-11-09
**Statut** : active — the former `## Suites` section of `CLAUDE.md`, moved as is (hygiene of `CLAUDE.md`); the commands themselves stay in `CLAUDE.md` § Test
**Référencé par** : `CLAUDE.md` (§ Conventions, § Doc)
**Dérivé de** : `CLAUDE.md` § Suites, commit `0a0a5b8`

To read before writing in `4_Firmware/` (code or tests) or in the tests of `5_App/`. The commands are
those of `CLAUDE.md` § Test; this document says what they play and the rules they enforce.

Three suites, two CI jobs; none of them is the whole suite.

`bash 4_Firmware/run.sh` (gcc, and python3 for steps 7 and 8; nothing written in the repository; `4_Firmware/traces`, the
lens traces, `4_Firmware/CMakeLists.txt`, `5_App/emount-bench.html`, `7_Docs/PROTOCOL.md`, `7_Docs/MANUAL.md`, `7_Docs/MANUAL.fr.md` and
`1_Board/Basilisk-v1.0_3-Gerber.zip` read in place) plays, in order:

1. each header of `4_Firmware/include` compiled alone (included twice); the pin table compiled
   (`-fsyntax-only`) for the C3, then refused, with its message, for a target without a table;
2. the fake 135 and its tests compiled with `-Werror` (like every program of the suite);
3. `test_lens135` (the fake 135: the behaviours of the Samyang reference, the faults received and
   emitted), `test_lens_std` (the fake Tamron F051 driven directly, without the simulated PHY), `test_phy` (the
   code common to both PHYs, `phy_common.c`: the stream, E_FRAMING and its bytes, injected E_BUS, the listening window, presence,
   the latch and the debounce of D2, the lost frame, the reading of the rails' FAULT, `fault_edge`, the board's sampling
   reread as long as an edge arrives during it, `fault_settle`, against a hand-written pin that has its status, the conversion
   into events, `fault_events`), `test_bench_core` (the whitelist of `bench_core`),
   `test_duration_guard` (the duration guard, `sim/test/duration_guard.h`: a child suspended by `SIGSTOP` for longer than
   its guard, then resumed, finishes with status 0 and without the guard's line; a loop is stopped by the guard, its line and
   status 1),
   then `send_guard.sh` (only `bench_core` calls the PHY's transmission), on the repository and on a copy
   where a faulty call is planted;
4. `replay` (the fake 135 against `4_Firmware/traces`: each traced request -> reply pair, 100 % expected),
   `test_journal` (the journal alone: shape of the lines, periodic lines silenced under `LOG ON`, ceiling, the transitions outside
   it under their own count, 8 KB ring, `dropped`, the generation that holds 512 `LOG OFF`; the recording,
   `CAPTURE`: each line in its `LOG ALL` shape, journal off and ring empty, no ceiling, its own references,
   which neither a loss nor `LOG` forget, its pieces numbered from its start, the full stop to the byte, a frame
   in pieces whole or absent), `test_led` (the real `led.c` alone: sequences
   of snapshots replayed at the 10 ms cadence, the USB link a function of the test, the intensity read at given instants), `test_sht40` (the sensor of board v1.0: the real
   `components/sensor/sht40.c` against the fake SHT40 bit by bit, `sim/sht40_sim.c`: a reading and its conversions,
   the bounded humidity, the absent sensor, a wrong CRC on each word, the bus held by the sensor in the middle of a byte
   then released, the bus held outside it then released, the stale value, the heater never requested), `test_store` (the
   board's store, the real `components/store/store.c`, compiled against a simulated ESP-IDF, `sim/idf/`: the headers
   it reads, its error codes those of ESP-IDF v5.3.2, compared with those the test writes by hand; the NVS, the queues and
   the task are fakes of the test, the task serving the deposits within the call: the reading stored, absent — the `mark` namespace
   not yet created, the key absent — or in error, any other code; the write and the erase done or failed, the erase
   of an absent key done; the state of the NVS at init, healthy, erased on its two codes, broken; the order of the deposits, the
   full queue), `test_session_script` (SESSION, TRANSACTION and HOTE
   against a minimal responder, `sim/test/phy_script.c`; recognition by LensType2 against a hand-written list, the 9 codes
   with flags `06` in the `0x08` and their declaration to `bench_core`, refused neighbours with flags `00`, and that list
   compared with the "Recognised Samyang" paragraph of `7_Docs/PROTOCOL.md`; rail FAULTs raised during a start-up that does on the
   wire exactly what it does without them; the resume position after a loss, a loss during the return to it, and across a restart of the
   board: its memory given by the test, `p->keep`, kept from one `bsk_session_init` to the next like the RTC memory of the
   board, its checksum recomputed separately from the definition of FNV-1a; session steps held back, the scripted PHY
   dating what arrives in between, and each minimum delay that follows an action of the board held in real time between the
   calls, each wait for the lens judged on the date of its events, and each of the five
   waits of the historical clock (`wait_for` of `session.c`) expired from the date of the event that sets it, read by a late
   step; the two windows of the handshake counted
   from the real movement of BODY_CS, and `p1` after `p0` and `b` deposited between two steps, through HOTE, at the real instant
   that the test gives like `main.c`, `bsk_session_real`; the values received out of range or invalid — the aperture
   reread and that of the ring, the inverted range of the 0x08, the bounds of the 0x06 empty after the margin — published unknown, read
   through HOTE and by the real `led.c`; `q` deposited between the 0x03 and the 0x04, its final acknowledgement and its reply through
   HOTE at the departure of the held-back 0x1C, dated by the scripted PHY, served like the board's transport; the AF bit of a goto
   over 30 pairs from its deposit, outside the interval, between the 0x03 and the 0x04, or postponed behind a held-back
   transmission; the mark announced once stored: `js`, `jx`, CMD_SET_MARK and the long press, the write held back or failed by the in-memory store, the
   reply deferred until its result, the previous mark published and nothing counted during the wait, the 2 s deadline
   written by hand, the write returned with the session left or the key left; the ring's gesture closed at its bound under an endless
   stream at +127, the setpoint unchanged, and the rest of its sum thrown away at the pause when the stream stops on the bound;
   the scale of thirds of a stop, in codes in the ring and in f/ in HOTE, checked step by step against a single hand-written list, each usual name also read
   at a probe, a code less than half a third away from the step that rounding alone does not name; a frame that is not the
   reply to the request in progress, injected during it — the `0x40` notifications of the 135 and the reply to another
   subcommand during CUSTOM, a `0x0B` and a `0x0A` that do not answer those of the Sony's init — ; a `0x08` that answers no request, in READY and
   during a return to the mark: the mark key, its read and the range unchanged, the return carried on; CUSTOM refused
   after its deadline, the late reply returned to no one, the refusal kept through a resume and through `b`, lifted by a
   power cut of the rails), `test_session135` (SESSION and TRANSACTION against
   the fake 135; init requests compared with `astro-normal.txt:222-254`; nothing of the reception reaches the session with lines
   at rest: in OFF after p0, in OFF after a removal, the rails being established; the start-up under `LOG ON` under
   a load of capped lines, rail FAULTs and bounces of XDETECT, each transition in the journal; CMD_ATTACH
   in a loop, its transitions bounded; the recording, `CAPTURE`, of the same scenario played three times, started before the
   135: the journal of `LOG ALL` line for line, `LOG` off as well as on, each frame of the wire reconstructed, the init
   whole, and the frames emitted the same, recording active or not), `test_host` (HOTE against a
   scripted session: each letter in READY and in each column of the state table of the spec § 4.5.1,
   `last_op`, `move_rc`, `t`, and the lines the page sends and its `expectFor` patterns, both read from `5_App/emount-bench.html`: each line played in each of these states, each pattern applied to
   each reply, among them the five of `g`, `FSTOPS` compared with the name column of `BSK_APERTURE_THIRDS`, `LENS_NAMES` with `T[]` of `lens_names.c` in both directions, and a page where one of these facts is changed refused (`run.sh`, `page_drift`); the name of a read-back aperture code on either side of each edge where it changes, and the code `a<f>` deposits at the powers of two and the rounding edges, by hand, and no call to `log`, `log2` or `log10` on `o`, `a` and `a<f>`; `z`, `:GT#` and the `* sht40` line against a scripted measurement, known, negative, at the roundings of the
   half degree, unknown for each reason, in each state; the condensation threshold of `z`, dew point and frost
   point on either side of 0 °C, at the edges of the domain of its formulas, undefined, its expected values computed separately
   from the formulas of the WMO CIMO guide, without the code under test; the host's seq wrapped around, never that of the button,
   set just below the wrap by `sim/test/host_seq.c`; `CAPTURE START|STOP|DUMP`, replies and refusals in every state,
   nothing deposited, the journal left off; the unload, `bsk_host_dump`, read byte for byte by a slow reader that
   takes nothing one time in three and only part when its pipe is full; the heap of `DEBUG`), `test_host135` (lines through HOTE, SESSION, MOUVEMENT and the fake 135; the `* rail` lines and the counters
   of `DEBUG` of a rail FAULT raised in the simulated PHY; the heap of `DEBUG` that `sim/stacks_sim.c` returns),
   `test_std` (SESSION, TRANSACTION and HOTE against the fake F051; the start-up under the same load as in
   `test_session135`), `test_stop_goto135` (a stop then a goto at each
   of the 167 phases of a VD cycle, in steps of 100 µs, against the fake 135: at rest or with a goto in progress, in both directions,
   the goto 0 and 250 µs after the stop, or one frame after for a goto of more than 1.2 s; judged on the emitted frames,
   no 0x1C after the 0x1D, and the position of the fake 135 at the COMPLETED acknowledgement, never on the published state of MOUVEMENT;
   each case right, the COMPLETED goto at its target: the hazard, named at the head of the program, is each COMPLETED goto off
   its target, the 0x1D taken up by the 135 before its stop there is finished);
5. each program of 3 and 4 recompiled under `-fsanitize=address,undefined -fno-sanitize-recover=all` and
   replayed: an ASan or UBSan error makes it fail (each program that has a duration guard, `GUARD_S`,
   receives `-DGUARD_S=60` there; 10 s of processor time otherwise, 20 for `test_std`);
6. the mutants of `sim/test/mutations.txt` then of `sim/test/mutations_std.txt` (`sim/test/mutants.sh`, at `-O0`, the
   duration guard raised, in processor time: below);
7. the release tooling, `sim/test/test_release.py`: the NVS guard (`nvs_guard.py`, which `build.sh` plays on the
   build's `flash_args`) on a hand-written partition table at the addresses of the build's table, the entries
   of the build and faulty copies that overlap the NVS; the manifest (`manifest.py`) compared, byte for byte, with
   a hand-written expected file, and its refusal of a wrong number of arguments;
8. the pin map, `sim/test/test_pins.py`: `components/phy/pins.h`, the signal tables of the manual in both languages and the
   netlist of the Gerber archive (`FlyingProbeTesting.json`, the pads of U4, the FAULT# and /EN of the rail switches, mount
   contacts 7 and 8) against one hand-written table, then a faulty copy of each.

What the `firmware` suite imposes on whoever writes in it:

- **A single list of sources**: `sim/test/programs.sh`, read by `run.sh` and by `mutants.sh` (under
  the root they are given: the repository, or the mutated copy). A program or a source added is added
  there. `test_store` alone reads the simulated ESP-IDF, `sim/idf/`, through its `LINKS`: no other source sees its headers,
  so that a pure-C component that included an ESP-IDF header does not compile on the host. Every program that compiles `components/host/host.c` compiles `components/led/led.c` and is linked with
  `-lm`; except `test_host`, which sets them, it compiles `sim/stacks_sim.c` and `sim/sensor_none.c` (the sensor before its first reading).
  `test_host` compiles `host.c` through `sim/test/host_seq.c`, which includes it as is and adds to it only `host_seq_set` (the
  last seq allocated, set by the test): no test function in the firmware. `test_session135`, `test_std`, `test_host135` and `test_stop_goto135` are linked with
  `--wrap` (`LINKS`) to note what the board does on the wire without touching the simulated PHY. `test_host` is linked with
  `--wrap` on `log`, `log2` and `log10`: it counts their calls on the aperture lines, none. It proves this of `host.c` on the
  host's libc, not of the board's binary, whose newlib defines `log2` as a `log`.
- **Expected values are written by hand**, from the reference (trace, capture, decompiled code, spec), never
  computed by the code under test nor by its constants: the 2 ms of the debounce are written `DROP`, not
  `D2_DROP_US`, which a mutant changes; the keys of the mark, the targets of 0x1D and the expected aperture
  codes are computed by hand. The expected bounds are those of the 0x06 ± 5.
- **Each mutant must be killed**: a block `@ <program> | <file relative to 4_Firmware/> | <function>`
  names the function (the name of its definition in the code, not a comment) where it replaces a text; that
  text is searched for in the code alone (comments removed, from the source as from the block, which contains
  none: `mutants.sh --code <file>`) and must appear exactly once in the body of the function
  (`mutants.sh --functions <file>`, locating rules at the head of `mutants.sh`). Outside any function
  (table, macro, `findings_std.txt`), the block names none and the text is unique in the whole
  file; a block without a function whose text is inside a function is refused. The mutant must compile
  (`-Werror` included) and make its program exit with 1. A mutation that does not apply at exactly one
  place, an unknown function, a mutant that does not compile, that survives or that dies otherwise (signal,
  timeout) make the suite fail; `run.sh` plays `sim/test/test_mutants.sh` (this locating, on a toy
  source) before the mutants. The mutants of a change are added at the end of the file; when moved code
  carries away the anchor of a block, the block is re-anchored, same rule, same program; a block whose rule is
  reversed is removed.
- **The duration guard**: a program that a mutant can make run forever has a guard (`GUARD_S`, `sim/test/duration_guard.h`,
  `setitimer(ITIMER_PROF)`), 10 s of processor time (20 for `test_std`); when it expires it writes "FAILURE: the program does
  not finish in <n> s (endless loop)" and exits with 1. It counts processor time, not wall-clock time: the machine that
  plays the suites also runs other work, a loaded machine slows a program without making it loop, and a suite's verdict
  does not depend on the load (the rule of `sim/fuzz/fuzz.c`). A suspended program consumes none:
  `test_duration_guard` checks it, on every `run.sh`, on a child stopped for longer than its guard. A program blocked
  without consuming processor time is not covered by the guard, and this is accepted: none of the programs guarded
  sleeps, forks or reads stdin, and under `mutants.sh` the `timeout` refuses it. `mutants.sh` raises the guard at `-O0` to
  180 s of processor time (`GUARD_O0`, `-DGUARD_S`), reports a mutant it kills as "killed … by
  the duration guard" and counts it separately (`killed: <n> (of which <m> by the duration guard)`, enforced by `test_mutants.sh`).
  It is at least 10 times the duration of the honest program a mutant targets, at `-O0`, under the load of `mutants.sh`
  (`nproc` mutants at a time, up to 13 in a row on the same program): a slowdown of less than 10× is
  never counted as killed. A targeted program without a guard (`test_bench_core`, `test_led`, `test_lens135`, `test_store`,
  `test_lens_std`) is stopped by the `timeout` of `mutants.sh` (`TIMEOUT_S`, `GUARD_O0` × 6 = 1080 s of real time): refused, never killed.
  The arithmetic of that `timeout`: a mutant that loops and gets a quarter of a processor consumes its 180 s of processor
  time in 720 s of real time, 360 s before the
  1080 s of `timeout`: it dies of its guard, killed, not refused; a sixth of a processor is the limit. The measurement, on
  2026-10-24: each program compiled as `mutants.sh` compiles it (`-O0`, same sources and options), played alone then
  in `nproc` copies at a time, the slowest kept; on the CI runner (trial `trial-771-marge`, run 2811:
  `ubuntu:24.04`, 12 processors, Intel Core Ultra 7 265H, loaded at the same time by a full suite played in a
  pod on the same host) and in a pod (WSL2, 12 processors, the same model, the worst of the rounds played: four for `test_session135`, `test_std`
  and `test_host135`, one for the others). These durations are real time: every program guarded is single-threaded (no
  thread in the sources it compiles, and one thread under ASan as well), so they bound its processor time from above and
  the margins of the table hold in processor time. A program that
  would fall below 10× raises `GUARD_O0` or gets faster, and the measurement is redone here.

  | program | alone, runner | 12 at a time, runner | 12 at a time, pod | guard at `-O0` | margin (the worst) |
  |---|---|---|---|---|---|
  | `test_session135` | 4.14 s | 10.07 s | 8.16 s | 180 s | 17.9× |
  | `test_std` | 1.74 s | 4.07 s | 3.35 s | 180 s | 44× |
  | `test_host135` | 1.14 s | 2.44 s | 2.28 s | 180 s | 74× |
  | `test_session_script` | 0.11 s | 0.27 s | 0.21 s | 180 s | 667× |
  | `test_phy`, `test_host`, `test_journal`, `test_sht40` | ≤ 0.01 s | ≤ 0.09 s | — | 180 s | > 2000× |
  | `test_lens135` (no guard) | 0.31 s | 0.73 s | 0.57 s | `timeout` 1080 s | 1479× |
  | `test_bench_core`, `test_led`, `test_store`, `test_lens_std` (no guard) | ≤ 0.03 s | ≤ 0.15 s | — | `timeout` 1080 s | > 2000× |

- **The findings of `test_std`**: a scenario against the fake F051 whose expectation is not met is neither
  fixed nor weakened: it is entered, with its reason and its citation, in `sim/test/findings_std.txt`,
  which `test_std` reads (path given by `program_args`, under the repository or under the mutated copy of
  `mutants.sh`) and displays. `test_std` turns red on a failure outside the list, on a scenario of the list that
  passes (the settled finding leaves it) and on an entry that names no scenario or has neither reason nor
  citation.
- **The fake lenses** plug into the simulated PHY and the bench through the common interface
  `sim/lens_sim.h`, each one through an adapter (`lens_sim_135.c`, `lens_sim_std.c`), without their code
  changing; an adapter refuses what its model cannot represent (the "stayed powered" state carries
  the service mode of the 135 and the page layout of the standard). The fake 135 has as bounds those of its `0x06`,
  13873 / 30738, is in READY at 16384 after its init (`POS_REST`), publishes 01 at offset 62 (its trace, M1:
  its benches turn the ring in aperture mode, bit set) and publishes a press of the button on the test's request
  (`l135_inputs_t`, offset 64 bit 3, with no other effect). The fake F051 (`sim/lens_std.c`) is written by hand
  from `7_Docs/E-Mount/tamron.md` and the private static analysis of its firmware; its constant replies are
  reconstructed from the fields that `tamron.md` publishes, every unpublished byte at zero; each [ASSUMED] parameter of
  `lens_std.h` is played on two values.
- **The simulated PHY** carries the board's listening window (`bsk_phy.h`, `bsk_phy_lines`): a byte from the lens
  enters the reception, and an injected E_BUS (`phy_sim_bus_error`) is reported, only with lines driven; releasing them,
  or the power cut on the fall of D2, empties the reception without reporting anything; LENS_CS is published in every case. A
  test that injects a transmission from the lens or an E_BUS therefore drives the lines first (`phy_sim_mounted`,
  `bsk_phy_lines(true)`), or lets the session drive them; a queue to fill behind the fall is filled by the
  changes of a rail FAULT (`phy_sim_rail_fault`), which pass into it with lines at rest.
- **The simulated PHY** carries the XDETECT latch like the board: `phy_sim_d2(false)` is the interrupt
  (power cut and latch in the call itself), which arms the 2 ms deadline (`d2_due`, an instant of
  `phy_sim_next`) at which D2 is reread (`d2_expire`). `phy_sim_next` does not count the debounce of
  insertion: a bench that sets D2 wakes the simulation itself 300 ms later. `test_lens135` and
  `replay`, which play the wire without SESSION, mount the lens before the bench (`phy_sim_mounted`, with no
  event): without it, the latch refuses the VD. The simulated PHY notes the state of the rails and the lines
  (`phy_sim_wires`: `test_session135` checks after each command that no line is driven without both
  rails; released lines set BODY_CS low there, the board's pull-down), injects a transmission
  from the lens outside the fake (`phy_sim_lens_raw`; `phy_sim_lens_raw_late`, its last bytes after the
  fall of `LENS_CS`, the Sony), raises the FAULT of a rail as the board's interrupt reads it
  (`phy_sim_rail_fault`: the level reread, judged by `fault_edge`, the state of the rail in `phy_sim_wires`, the count in
  `bsk_phy_stats`) and loses a frame in one direction or the other, or receives it wrong (an E_FRAMING in its place, which
  carries its bytes), as the test chooses (`phy_sim_fault`); the fake lenses are not changed by it.
- **The scripted PHY** (`sim/test/phy_script.c`) has neither the latch (its commands return `true`) nor the listening window (the
  test hands back its events whenever it wants); each
  of its messages is cited; a scripted motor (`motor()` of `test_session_script.c`, plugged in by `on_send`)
  isolates each transition; `fail_sends` makes transmissions fail; `ps_rail_fault` returns a rail FAULT as the
  PHY returns it, with the state of the rail from the last command noted. The frames of the Sony FE 24-105 G are copied there from
  the author's captures (`7_Docs/E-Mount/traces/emount-bench-2026-09-28T…`) and decoded by
  `fr_decode`.
- **The fake SHT40** (`sim/sht40_sim.c`) provides the bus lines of `components/sensor/sht40.h` and replies bit by bit,
  on a virtual clock that only the code's wait advances, from the sensor's datasheet (`0_Datasheets/`); what
  it does not say and the model fixes is declared at the head of `sim/sht40_sim.h`. The test chooses its raw signals, makes it
  absent, falsifies the CRC of a word, holds it in the middle of a byte of zeros (`sht40_sim_stuck`, the worst case of a
  reset of the chip in the middle of a reading) or shorts SDA; it notes the commands received, which `test_sht40`
  compares (0xFD and 0x94, never the heater). The expected conversions are computed separately, from the formulas of the
  datasheet, and the CRC is held by its example (`CRC(0xBEEF) = 0x92`).
- **The in-memory store** (`sim/store_sim.c`, same interface as `components/store/store.c`; `hold`
  holds back the results like the board's task; `fail` fails the writes, `fail_get` returns the reads in error,
  `nvs` is the state of the NVS it returns): each bench starts from an empty, healthy store
  (`store_sim_reset`); a mark expected at start-up is preloaded (`store_sim_poke`, key computed by
  hand).
- **The programs' arguments** are in `program_args` (`sim/test/programs.sh`), mandatory:
  the traces for `test_lens135`, `replay` and `test_session135`; the page then `CMakeLists.txt` (PROJECT_VER)
  for `test_host`; `7_Docs/PROTOCOL.md` for `test_session_script`; the list of findings for `test_std`, under the given
  root. `run.sh` declares the four files read outside `sim/test` (`TRACES`, `PAGE`, `VERSION`, `PROTOCOL`) and passes them
  to `mutants.sh` (`mutants.sh <traces> <page> <version> <protocol>`). The translation of the page's patterns by `test_host` (`js_re`)
  renders `\d` of a set (`[\d.]`).
- **What no host test plays**: what is compiled only by ESP-IDF — `components/phy/phy.c` (the
  stream and the sampling on the UART, its listening window (RXD detached from the UART and pulled low with lines at rest, the generation
  of the window read by the task), the interrupt of D2, its power cut, its critical sections, the `esp_timer` of
  the debounce, its callback and its fallback, the setting of the ENs as outputs and their polarity, the interrupt of the rails' FAULTs,
  the pin accesses of its sampling, its queue and the order in which `bsk_phy_poll` returns it with presence, shown by reading
  at the head of `bsk_phy_poll`, their configuration and their reading at start-up),
  of the board's store, the real NVS and FreeRTOS (`test_store` plays `components/store/store.c` against their fakes: neither
  the flash, nor the duration of a write, nor the scheduling of its task, nor the watchdog), `main/main.c` (the
  resume position in RTC memory, and the reset causes that make it be reread), `components/led/led_board.c` (the
  rendering on the board, the USB link it gives `led.c`), `components/host/host_usb.c` (including the `CAPTURE` buffer, its unloading under the output
  lock, the writing on the USB and what it accepts, the heap of `DEBUG`), `components/sensor/sensor_board.c` (the SHT40 lines in open
  drain and their half-period, the reading task, its priority, the copy of the last reading under a critical section).

`bash 5_App/run.sh` is the same command as the CI's `test` job: `5_App/test/test_app_vm.cjs` (which
receives the directory of the lens traces) and `5_App/test/test_app.js`, the tests of the bench page (the board's
sensor, `z`, displayed in FR and in EN, lens mounted or not, included). The
same job then plays `bash 5_App/tool_station/run.sh`, the test of the `tool_station` tool (python3,
`5_App/tool_station/test_tool_station.py`). The lens traces are in `4_Firmware/traces`, read in
place by `4_Firmware/run.sh` and by `5_App/run.sh`.

## What the relevance probe plays

The probe `.gitea/workflows/probe-test-relevance.yml` (launched at review, outside the CI) plays the command of
`CLAUDE.md` § Test twice: on the delivered head, then on the base code with the head's harness (`## Harness`).
It plays it under `env -i`, with `LCARS_PROBE=1`, which it alone sets. The three suites are played there as above,
except step 6 of `4_Firmware/run.sh` (`test_mutants.sh` and the mutants), which `run.sh` does not play when
`LCARS_PROBE=1`, and says it does not play. Reasons:

- the probe asks whether the suite notices the removal of the delivered code; the mutants measure something else, the strength of the
  tests, and the CI's `firmware` job plays them on every PR;
- each program a mutant targets is one of those of `sim/test/programs.sh` (`mutants.sh` refuses the others),
  which steps 3 and 4 play on the code of the tree and step 5 replays under ASan and UBSan;
  `test_mutants.sh` plays only a toy source;
- on the pass over the base code, a block anchored in code that the delivery adds is not found there: `mutants.sh`
  would fail on an anchor, not on a test;
- played twice, they took the probe to the ceiling of its job (`timeout-minutes`, 20, the rail's waiting limit),
  killed without a verdict. The measurement, without them, is at the head of the probe.

Outside the probe, `LCARS_PROBE` is not set and `run.sh` plays step 6.

## The fuzzing bench is not the suite

`4_Firmware/sim/fuzz/` (its `README.md` gives its commands, `RAPPORT.txt` its campaign) is a gcc bench that generates
cases from a seed, replays them and reduces them, under ASan and UBSan. It is outside `CLAUDE.md` § Test and the CI:
neither `run.sh`, nor `mutants.sh`, nor `ci.yml` call it, and its `fuzz_*` entries of `sim/test/programs.sh` are
played there by no one. Its oracles knowingly depart from "expected values are written by hand": a case drawn at random is
judged by a property, never computed by the code under test. The departure holds only for the bench; a case it finds
enters the suite only through the ticket that fixes its hole, according to this whole document.
