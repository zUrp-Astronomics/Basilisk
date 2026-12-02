# The firmware fuzzing bench

[Français](README.fr.md)

**Date** : 2026-10-25
**Dernière révision** : 2026-10-30
**Statut** : active — the fuzzing campaign: F1, the gcc bench and the targets called alone; F2, the SESSION facing the rogue lens; F3, the rogue host and the secondary harness of `bsk_session_command`; F4, the byte targets under libFuzzer, on the runner, and the host line as a byte harness
**Référencé par** : `7_Docs/SUITES.md` ("The fuzzing bench is not the suite"), `RAPPORT.txt` (beside it),
`4_Firmware/verification/V1-defauts-contrats.md` (the reproductions of C01 and C02)

A gcc bench that generates cases from a seed, replays a stored case identically and reduces a case that fails, under
ASan and UBSan. It is **not** the suite: neither `## Test` of `CLAUDE.md`, nor `4_Firmware/run.sh`, nor `sim/test/mutants.sh`,
nor `.gitea/workflows/ci.yml` calls it or reads this directory (the reason: the relevance probe replays
`## Test` twice under a 20 min ceiling). The report of its campaign is `RAPPORT.txt`, its cases are under `cases/`.

## What looks like a defect and is not one

- **The oracles are properties, not expected values written by hand.** This is a deliberate exception to `SUITES.md`
  ("expected values are written by hand"): a case drawn at random has no expected value. What remains of the rule: an oracle
  is never computed by the code under test. The model of the whitelist (`fuzz_bench.c`), the transition table and the
  T_max (`fuzz_rtc.c`), the SHT40 conversions and the condensation threshold (`fuzz_sht40.c`, `fuzz_climate.c`) are
  written here, each with its source cited; none calls a function of `bench_core.c` other than `bsk_bench_send`. The exception does not extend to
  the suite.
- **A stored case does not enter the suite.** A case of `cases/` that fails would turn the CI red: it enters only through the
  ticket that fixes its hole, following `SUITES.md` in full (expected value written by hand, mutants killed, ASan and UBSan, duration
  guard, `programs.sh`).
- **A finding is never fixed here.** The bench touches neither `components/`, nor `include/`, nor `main/`: the
  finding goes to the report, its fix is a separate ticket, decided by the author. No guard is added
  downstream of the trust boundary as a fix.
- **`bench_core` receives no bypass** (`CLAUDE.md` § Interdits): its emissions are observed through
  `-Wl,--wrap=bsk_phy_send`, like `test_session135`. This is why the bench lives under `sim/`: `send_guard.sh`
  refuses a `bsk_phy_send` named outside `sim/`.
- **No byte of lens firmware, no decompiled excerpt.** The seeds are the frames of the traces
  (`sim/sources135.c`, copied from `traces/`) and values at the limits taken from the headers.
- **The `fuzz_*` entries of `sim/test/programs.sh`** give the sources of the harnesses (a single list of sources,
  `SUITES.md`); `run.sh` and `mutants.sh` name their programs one by one and play none of them.
- **The fake lenses, `sim/phy_sim.c` and `sim/test/phy_script.c` do not change**: the bench links them as they are.
  The rogue lens (`rogue_lens.c`) wraps a fake lens through the `sim/lens_sim.h` interface; what it cannot
  represent (the refused "left powered" state, the stall, the out-of-model of the wrapped lens), it returns as is, and the
  bench does not judge the end of such a case.
- **An emission seized by the rogue lens leaves shifted by its own duration**, even without being transformed: it only
  knows it whole. With no rule set, nothing is seized or shifted. This is not the imitation of a real lens: the
  consistency of what the lens says is not ours to ensure (`plans/survie.md` § 1).
- **The SESSION bench takes one step per 1 ms tick** (the loop of `main/main.c`), and skips the ticks where neither the PHY nor the
  SESSION has anything to do; the suite, for its part, takes one step at each PHY event. The step delay is the deviation from
  this rhythm, bounded below the 10 s of the watchdog.
- **The duration guard counts processor time** (`setitimer(ITIMER_PROF)`), not wall-clock time: a loaded pod or
  runner does not cause a case that returns control to fail.

## The commands

All go through `fuzz.sh`, which runs from anywhere; `<out>` is a directory outside the repository, where the
harnesses are compiled.

    bash 4_Firmware/sim/fuzz/fuzz.sh build <out>                           # the eleven harnesses, options of the suite + SAN of run.sh
    bash 4_Firmware/sim/fuzz/fuzz.sh campaign <out> <target> <seed> <n>    # n cases; the failures reduced, stored under cases/<target>/
    bash 4_Firmware/sim/fuzz/fuzz.sh enum <out> [<procs>]                  # SHT40 (words), journal (limits), z and :GT# (pairs)
    bash 4_Firmware/sim/fuzz/fuzz.sh replay <out> <case>                   # one stored case, what the target observes, its verdict
    bash 4_Firmware/sim/fuzz/fuzz.sh reduce <out> <case> <reduced>         # as long as the same check fails
    bash 4_Firmware/sim/fuzz/fuzz.sh replay-all <out>                      # each case twice, outputs compared byte for byte
    bash 4_Firmware/sim/fuzz/fuzz.sh bite <out> [<harness>]                # the faults of faults.txt: each oracle must bite
    bash 4_Firmware/sim/fuzz/fuzz.sh libfuzzer <out> <target> <s> [<g>]    # F4: one byte target under libFuzzer, s seconds at most

The targets: `rx` (stream reception, `components/phy/phy_common.c`), `lens_rx` (`components/session/lens_rx.c`),
`bench` (`bsk_bench_send` against the model of the whitelist), `sht40` (`components/sensor/sht40.c` against the fake
sensor), `climate` (`z` and `:GT#` of `components/host/host.c`), `journal` (the formats of `components/journal/journal.c`),
`rtc` (the resume memory read back by `restore_init`, `components/session/restore.c`), `session` (F2: the SESSION,
TRANSACTION, `bench_core` and the journal facing the rogue lens, on the simulated PHY), `host` (F3: the HOST layer,
`components/host/host.c`, between the USB and the same SESSION), `command` (F3: `bsk_session_command` with an arbitrary command),
`line` (F4: the HOST layer above a scripted session, bytes from the USB as input).
Each harness, `fuzz_<target>`,
states at its top its caller contract, the format of its cases and each check with the property (P1 to P11) and
the source it holds to.

A harness alone: `fuzz_<target> campaign <seed> <n> <dir>`, `replay <case>`, `reduce <case> <out>`, `write <seed>
<i> <out>` (the i-th case of the seed, without playing it), `first <seed> <n>` (up to the first failure, without storing
anything: the command of the bites), and its own commands (`fuzz_sht40 words`, `fuzz_journal enum`, `fuzz_climate
pairs <t_from> <t_to>`).

## The rogue lens and the scenario engine (F2)

- **The rogue lens** (`rogue_lens.h`, `rogue_lens.c`): an adapter of `sim/lens_sim.h` that wraps the fake 135 or the
  fake standard lens. Rules set by the bench seize the emissions of one type and delay them, lose them,
  duplicate them, swap them with the next one, mutate a field or the length in the frame (checksum recomputed), change the
  class, mutate a raw byte without recomputing the checksum, cut the emission (a frame start with nothing after), drop
  LENS_CS before the last bytes (the Sony), or store them to replay them later (a response from a previous
  session). The bench adds its own emissions to them (templates from the traces and the protocol, raw bytes) and forces LENS_CS.
- **The scenario engine** (`fuzz_session.c`): the virtual time of the simulated PHY, one step per tick, the step delays,
  D2 (and the lens power with it or not), the lens left powered, the FAULTs of the rails, the bus
  errors and the lost or false frames of `phy_sim.c`, the barrel button of the fake 135, the NVS read back (any
  value under the key the lens causes to be computed, failed reads or writes, the full queue:
  `sim/store_sim.c`), and the commands a host line can produce.
- **A SESSION case** is an 8-byte header (the model, the journal, the prefix) followed by 12-byte events
  (the wait since the previous one, the operation, its parameters): the expanded list, prefix included. The prefixes are
  taken from the suites (READY, a goto, a mark, a loss, a CUSTOM, a return to the mark, a stop followed by a goto,
  a fault, the driver's homing); the reduction of a SESSION case removes whole events, then neutralises some,
  120 attempts at most (`FZ_GRAIN`, `FZ_TRIES`: one attempt there costs a whole scenario).
- **The SESSION oracles** (at the top of `fuzz_session.c`): the transition table, the T_max, the minimal physical
  delays, D2 and the lock, the button finger, the model of the whitelist (`whitelist.h`, shared with `fuzz_bench.c`),
  each written by hand with its source. The bench reads the firmware through `--wrap` on calls between compilation units
  (`sim/test/programs.sh`, `fuzz_session`), never by calling a `static` function.
- **The summary of a SESSION campaign** adds the coverage of the deep states (`fz_summary`): the cases that reached
  READY, a goto in flight, RESTORING, RECOVERING, FAULT, a stored mark, a CUSTOM in flight; the cases per prefix; what
  the two internal contracts saw; what the rogue lens transformed.

## The rogue host and the secondary harness (F3)

- **The same engine.** `fuzz_host.c` and `fuzz_command.c` include `fuzz_session.c`, compiled with `FZ_HOST` or
  `FZ_COMMAND`: the cases have the format of F2 (the operations O_LINE, O_CMDX and O_STORE are added at the end of
  the enumeration, and the cases of F2 replay identically), and all the oracles of F2 remain active.
- **The rogue host** (`rogue_host.h`, `rogue_host.c`): a case carries the bytes received over the USB, 6 per O_LINE event. The framing of the
  board (`rx_task` of `host_usb.c`, which is not compiled on the host) is copied there by hand: `\r` ignored, leading
  whitespace skipped, `:` … `#` for Moonlite, 255 bytes at most, a line with a NUL or too long discarded. Each delivered line
  goes to the real HOST layer as `bsk_host_usb_service` hands it over (one per loop turn, after `bsk_host_observe` and
  `bsk_session_real`; a deferred response asked for again by `bsk_host_later` at each turn, no line taken before it:
  `bsk_host.h`, `main/main.c`). The commands of the F2 scenarios become their lines. The lines are drawn from a
  grammar of `PROTOCOL.md` § 2 to § 4 at the limits, as arbitrary bytes that the framing splits, in bursts behind a
  deferred line, and as polling at 5 Hz. The store can hold back its operations (O_STORE), like the store task of
  the board: this is what makes the responses of `js` and `jx` deferred.
- **What judges a response** is written by hand at the top of `rogue_host.c`, command by command, from `PROTOCOL.md` and the
  spec § 4.5.1: P10 (the end, one line, 15 characters, never `ok` in an error, the buffer, the form), P4 on the HOST side
  (a number only if its flag allows it), the admission of B4 (a) (what HOST deposits or not, against the published state and
  the first acknowledgement of the session) and the bounds of the deferred responses. The bench calls no function of `host.c`
  to judge `host.c`: it reads the snapshot (`bsk_session_status`) and sees the deposits through
  `--wrap=bsk_session_command`. HOST reads the acknowledgement queue: the bench judges them at their deposit (`session_ack`).
- **The secondary harness** (`fuzz_command`) deposits, mixed with the F2 scenarios, arbitrary `bsk_cmd_t` (O_CMDX: `op`
  outside the enumeration once in forty, `arg` at the limits or arbitrary). A finding there is a hole only if a
  host line leads to it: `host.c` deposits only the `op` of the enumeration, and for `CMD_LENS_CUSTOM` an `arg` of -1 or
  from 0x00 to 0x22. Otherwise it is an internal contract.

## libFuzzer and the host line (F4)

- **The byte targets under libFuzzer**: `rx`, `lens_rx`, `bench` and `line`. `LLVMFuzzerTestOneInput` (`fuzz.c`, under
  `-DFZ_LIBFUZZER`) plays the case through the harness's `fz_run` and judges it by its `FZ_CHECKS`: nothing is written twice.
  A case longer than `FZ_CAP` is discarded from the corpus (the gcc driver would not read it back). Any check that fails,
  and any error of a sanitizer, stops the campaign on its case; the number of cases played is printed at the end
  (`SUMMARY libFuzzer`). The duration guard there is libFuzzer's `-timeout=10` (10 wall-clock s, the 10 processor s of the
  gcc driver).
- **The scenario targets are not there** (`session`, `host`, `command`): at a few cases per second, libFuzzer
  learns almost nothing there. The other targets of F1 (`sht40`, `journal`, `climate`, `rtc`) are not
  played under libFuzzer either: their enumerations already cover their whole domains, except `rtc`.
- **`fuzz.sh libfuzzer`** does everything on one target: the gcc driver and `lf_<target>` (clang, `-fsanitize=fuzzer,address,
  undefined` and the rest of SAN; its warnings printed without stopping: the suite and its options are gcc's), the
  seeds (1000 cases of the generator, seed 1, through `write`, and the stored F1 cases of the target; never a
  scenario case, of another format), the campaign under `-max_total_time` (the ceiling set before launching), the replay of each
  finding by the gcc driver, twice, its reduction and its hexadecimal (the case is brought back from the run's log:
  `xxd -r -p`), then the coverage of the seeds alone and of the final corpus (`-runs=0 -print_coverage=1`), compared function
  by function and line by line, in `components/`. It only runs where clang and libFuzzer are: the runner
  (`.gitea/workflows/trial-804-libfuzzer.yml`); neither the pod nor the suite has them.
- **A libFuzzer case exists for the project only once replayed by the gcc driver** (the suite is gcc's, the one the CI
  judges): stored under `cases/<target>/` if it replays identically twice, reported "not reproduced under gcc" otherwise.
- **`fuzz_line`**, the host line as a byte harness: a 32-byte header chooses the session (two states that
  alternate, the snapshot, the sensor, `DEBUG`, the acknowledgements), then come the bytes received over the USB, framed by
  `frame_byte()` (`rogue_host.c`) and served as `bsk_host_usb_service` serves them (one line per turn, `BSK_HOST_LATER` asked for again at
  each turn). The session is scripted, like that of `sim/test/test_host.c`: the real one would cost one F2 scenario per
  case. It holds to the contract of `bsk_session.h` and gives only the reasons the real session gives for each command
  (`cmd.c`, `motion.c`, `mark.c`, `txn.c`): a reason it does not give would make `f<n>` return an `er link …` of
  more than 15 characters, a false finding. Its oracles are those of F3 that are judged without a scenario: P10 (the end,
  the buffer, one line, 15 characters, never `ok` in an error), P6 mute, the bound of the deferred response; the form
  command by command, P4 on the HOST side and the admission of B4 remain with `fuzz_host`, because they depend on what the
  real session does.

## The driver, the case format, the replay, the reduction

- **The driver** (`fuzz.c`, `fuzz.h`) provides `main`; a harness provides its target (`fz_run`), its generator (`fz_gen`)
  and its checks (`FZ_CHECKS`). Compiled with `-DFZ_LIBFUZZER`, it provides `LLVMFuzzerTestOneInput` instead of
  `main` and the commands (F4, below).
- **Determinism**: neither `rand()` nor wall clock. The generator is a seeded splitmix64 (`fz_seed(seed, i)`:
  the i-th case of a seed is always the same), and the time of each target is virtual. The wall clock serves
  only to print the throughput of a campaign.
- **A case is the expanded input**, a sequence of bytes that the target reads (a stream, operations, a memory): it
  replays as is, even after a change of the generator. It is stored under `cases/<target>/`, one file per case, named
  `<property>-<check>-g<seed>-<i>.bin`. The ticket that fixes its hole keeps it as a regression, renamed
  `pass-<property>-<check>-g<seed>-<i>.bin`: its expected verdict is then `VERDICT pass` (the 33 P8 cases
  and the three cases of `cases/command/` that an internal contract made fail, their defects fixed).
- **The replay** (`replay`) prints what the target observes then `VERDICT pass` or `VERDICT FAILURE <property>
  <check> (<source>): <what happened>`; two replays of a case give the same output, byte for byte
  (`replay-all` checks it, with the verdict the case's name carries). An error of a sanitizer also prints its
  report, on the error output.
- **The reduction** cuts the case to the shortest prefix that still fails, removes pieces from it (halves, quarters…
  down to the byte), then sets bytes to zero, as long as the **same** check fails; each attempt runs in a
  child process, so that an error of a sanitizer (P1) or the duration guard (P2, 10 processor s per case,
  `-DFZ_GUARD_S`) kills only the attempt. It does not know the structure of the case: an operations case may remain long (removing bytes shifts
  the operations), and a reduction may slide towards another place of the same check — the replay says so.
- **The campaign** stores the first failure of each check, reduced, and counts the others; a process killed by a
  sanitizer or by the guard writes the current case, unreduced, into `<dir>/P1-sanitizer-g<seed>-<i>.bin` or
  `<dir>/P2-guard-g<seed>-<i>.bin`, and says how many cases it played (`SUMMARY … interrupted`); `reduce` reduces it
  afterwards (same outcome: P1 or P2), and `replay-all` expects there the sanitizer's report or the guard's line.

## The reproductions of verification V1 (C01, C02)

`repro_v1.sh <out> [<scenario>]` compiles `repro_v1.c` with the sources of `test_host135` (read from
`sim/test/programs.sh`, its program replaced by `repro_v1.c` and `rogue_lens.c`) and plays it: the fake 135 under the rogue
lens, the real SESSION, TRANSACTION, `bench_core` and HOST layer. Each scenario judges a property written by hand
at the top of `repro_v1.c`, which failed on the code V1 read (`VERDICT … DEFECT`, code 1) and must hold after the
fix (`VERDICT … HOLDS`): those of C02 and those of C01 hold; two
controls play the same bench without the fault and hold. These are not stored cases: `replay-all` does not see them, and
like them they enter the suite only through the ticket that fixes their defect (C02: `t_mark_c02`,
`sim/test/test_session_script.c`; C01: `t_custom_bus_now` and `t_custom_bus_held`, in the same place, and `t_custom_bus`,
`sim/test/test_host135.c`). The report that exploits them is
`4_Firmware/verification/V1-defauts-contrats.md`.

- `c01-now`, `c01-held`: a `CUSTOM READ` whose emission fails after the write (the simulated PHY sends it,
  then returns E_BUS_WRITTEN: `phy_sim_send_bus_written`; `phy_sim_send_bus_error`, for its part, emits nothing), emitted right
  away or held until the 0x04; its response delayed by 40 ms by the rogue lens ended the next `CUSTOM READ`,
  which since the fix of C01 is refused `er link desync`. `c01-write` (an observation, without verdict): a `CUSTOM WRITE 21`
  returned `er link bus`, the flash of the fake 135 stored;
- `c02-focal`, `c02-loss`: `js` waiting for its write (the store holds back its operations), then the long
  release of the button in the 0x05 that changes the key of the mark (a changed focal length, or the first 0x05 after 2.2 s of
  loss): the button's write replaces the gesture of `js`, which never receives a response.

## What the bench does not play

AFL++ (a single guided tool is enough). The electrical side and the real time of the board.
The `static` functions (`decode` of `mark.c`, `rx_task` of `host_usb.c`) are reached only through the public API. The
USB framing (`rx_task`, ESP-IDF) is not compiled: the rogue host copies its rules by hand (`rogue_host.c`), and what
it does with a line of more than 255 bytes or with a NUL belongs to the hardware bench. The sensor of `fuzz_host` is
`sim/sensor_none.c` (the unknown measurement): measured `z` and `:GT#` are the business of `fuzz_climate` (F1).
What no host test plays (`phy.c`, `host_usb.c`, `sensor_board.c`, `main.c`: `SUITES.md`) is not played here either.
