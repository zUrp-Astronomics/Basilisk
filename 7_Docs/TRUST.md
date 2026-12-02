# The firmware trust report

[Français](TRUST.fr.md)

> **Scope.** This revision applies to the firmware of `main` at commit `13f5621` (firmware 1.3) and to the checks cited
> below. It replaces the revision of 2026-10-25 (commit `0bff024`), which git history keeps. The only trial on the v1.0
> board carried the v1.0.0 release (built from `be2e877`), not this firmware: everything merged after `be2e877` is
> checked only by the host suites and the fuzzing bench (§ 1).

**Date** : 2026-10-25
**Dernière révision** : 2026-11-03
**Statut** : actif — the English translation, complete, of `TRUST.fr.md` (self-assessment of the firmware of `main` at commit `13f5621`, firmware 1.3)
**Référencé par** : `README.md` (§ Interfaces et développement, § Interfaces and development), `7_Docs/TRUST.fr.md`, `7_Docs/README.md`, `7_Docs/README.fr.md`, `7_Docs/MANUAL.md` (§ Where implementation knowledge lives), `7_Docs/MANUAL.fr.md` (§ Où vit la connaissance du code), `CLAUDE.md` (§ Doc)
**Dérivé de** : `7_Docs/TRUST.fr.md`

This document says how Basilisk's firmware was produced and checked, what is proven, what is judged sound and what
remains weak, so that one can decide, on evidence, whether to plug a lens worth several hundred euros into the board.
It is a **self-assessment**: it is written by an agent of the fleet that did not write the firmware, and judged like
any delivery. It claims no outside label. Its external sources are two reviews by **Codex**, another LLM, with biases
different from the producer's: the audit of 2026-10-23 (its conclusion, `audit-basilisk-conclusion-qualifiee.md`, and
its register of 44 observations, `audit-basilisk-registre.csv`) and the closure review of 2026-10-26
(`relecture/codex-cloture-2026-10-26/`: `RAPPORT.md`, and `CONSTATS.json`, 29 findings C01 to C29). Their reports are
kept in the workshop and are not published: we quote their conclusion and their findings, whose fate appendices A and B
give.

It describes the code of `main` at commit `13f5621`. Since the previous revision, 50 PRs have been merged
(`git log --first-parent --merges 0bff024..13f5621`): the fuzzing bench (F1 to F4), the check of the closure review
against the code (V1, V2) and its fixes (M1 to M8), the recording of a lens, the names and comments of the code in
English (§ 4).

## 1. What the firmware promises

**The functions.** Power up and initialise the lens as soon as it is mounted; drive focus and aperture; publish what
the lens reports (position, limits, aperture, name); keep one position, the mark, in the board; handle removal, link
loss and restart; record, for the lab, what goes over the bus (below). The contract is `7_Docs/PROTOCOL.md`; the
letters `f r e a d s c` stay Pinefeat-compatible byte for byte.

**The meaning of results.** Three stages are kept apart:

- **command accepted**: `ok` to `f<n>` says the goto is admitted, within the limits, nothing more; the limits then judge
  again each send of its `0x1D`, at the deferred start and at the resends (`PROTOCOL.md` § 2, line `f<n>`; #830);
- **move finished**: read afterwards, `e` then `g`: `ok` arrived, `aborted`, `stall`, or `unconfirmed` when the stop
  was neither acknowledged nor followed by stillness (`PROTOCOL.md` § 2, line `g`);
- **mark stored**: `js` answers `ok` only once the mark is written to NVS, `er store` otherwise (`PROTOCOL.md` § 2,
  line `j`; #747), and always receives its response: a long press released during the write is refused `er busy`
  (#825).

`q` answers once the `0x1C` has left, or with an error: a stop sent, not yet confirmed
(`PROTOCOL.md` § 2, line `q`; #743).

**The compatibility scope.**

| Level | Lenses | Evidence |
|---|---|---|
| Plugged into the v1.0 board | Samyang AF 135 F1.8 FE | the human's statement, 2026-11-02: power and identification, hot plugging and removal, mark, focus, aperture, the software answers; **v1.0.0 release** (firmware 1.3, `be2e877`), not the firmware of `main` (below) |
| Plugged into a board, previous record | Samyang AF 135 F1.8 FE, Sony FE 24-105 F4 G OSS | maintainer's record, 2026-10-19, unpublished: init, homing, mark, goto, button, switch, `p0`/`p1`, hot removal, lens swap; firmware 0.9 |
| Taken from traces | the 135 (`4_Firmware/traces/`, 2026-09-20), the Sony (`7_Docs/E-Mount/traces/`, 2026-10-08, #544) | `replay` replays each traced pair, 100 % expected; the Sony frames feed the scripted PHY |
| Simulated only | Tamron F051 (`4_Firmware/sim/lens_std.c`) | never plugged; one declared gap, `sim/test/findings_std.txt` |

The other Samyang lenses recognised by signature (`PROTOCOL.md` § 2, "Recognised Samyang") are neither plugged nor
simulated.

**The trial on the v1.0 board.** What the human stated (on 2026-11-02, made precise on 2026-11-03; workshop,
`scratchpad.md`):

- the v1.0 board, after an adjustment of the pogo pins' tolerance;
- the firmware of the GitHub v1.0.0 release, published on 2026-10-20, built from `be2e877`: `v` returns `1.3` there
  (`PROJECT_VER`, `4_Firmware/CMakeLists.txt` at that commit);
- the Samyang AF 135 F1.8 FE lens;
- what works: power and identification, hot plugging and removal, the mark, focus, aperture; the software answers;
- the limit found: the USB-C connector works in one orientation only. From the reading of the schematic
  (`1_Board/Basilisk-v1.0_1-Schematics.pdf`, CN1; workshop, `scratchpad.md`, 2026-11-02), D+ and D- are connected to A6
  and A7 only, not to B6 and B7. It is a hypothesis, to be confirmed by the routing or with an ohmmeter, and to be fixed
  in the next revision of the board;
- the human will repeat the trial with the final firmware.

No record of this trial is published: this paragraph reports what was stated, nothing more.

**What the trial does not cover.** Everything merged after `be2e877`, 90 PRs (`git log --first-parent --merges
be2e877..13f5621`), has been checked only by the host suites and, for the code from before M1 to M8, by the fuzzing
campaigns (§ 4); none of it has run on the board. This includes the fixes from Codex's audit (appendix A: from #672
to #789), those from the closure review (M1 to M8, appendix B) and the recording of a lens. The firmware of `main`
returns `1.3`, like the v1.0.0 release (`4_Firmware/CMakeLists.txt:15`): `v` does not tell the two apart.

**The recording of a lens.** `CAPTURE START`, `STOP` and `DUMP` (#841 for the board, #851 for the bench page;
contract: `PROTOCOL.md` § 3.2) store in RAM the lines that `LOG ALL` would write, with neither cap nor loss, and dump
them on demand, at the reader's pace. Nothing is sent to the lens, nothing is written to flash (the human's decision,
`PROTOCOL.md` § 3.2); the recording is lost when the board restarts. The 112 KB buffer is in static RAM, reserved at
build, never taken from the heap (`4_Firmware/components/host/host_usb.c:39`, `:56`). The room it leaves to the heap is
estimated, not measured on the board: on the order of 56 KB free (`PROTOCOL.md` § 3.2); `heap_free` and `heap_min` of
`DEBUG` will measure it. The tests: `test_journal` (`t_capture_lines`, `t_capture_cap`, `t_capture_form`,
`t_capture_chunks`, `t_capture_full`), `test_host` (`t_capture`, a slow reader), `test_session135` (`t_capture_bus`, a
scenario of the fake 135 played three times, the journal of `LOG ALL` line for line) and `test_host135` (`t_heap`). The
dump over USB (`host_usb.c`) is played by no host test (`7_Docs/SUITES.md`, "What no host test plays"), and the
recording is absent from the v1.0.0 release.

## 2. How it is organised to keep it

| Choice | Implementation | Exceptions |
|---|---|---|
| A single task decides | the loop of `app_main`, `main/main.c:53-61`: the session, then HOST | the interrupts of `phy.c` (the cut on removal), the receive, USB, log, store and sensor tasks: they carry, they do not decide (O36) |
| A single path to the lens | `bench_core` alone calls the transmit, on an allowlist (`components/bench_core/bench_core.c`, `PROTOCOL.md` § 1, rule 7); upstream, the command box refuses a command outside its contract before any narrowing of its argument (#818) | `CUSTOM WRITE`, to the 135 only, the human's decision (`svc135_allowed`); the init's `0x09`, which every body sends, touches an accessory flag of the V-AF 24, a reservation written at the head of `listed_size` |
| A single decoder, which validates | `session/lens_rx.c`: an out-of-domain value is published unknown (#728); a frame not read touches nothing (#819), a short `0x05` does not publish the fields it does not carry (#825) | none |
| One owner per datum | the `p0` hold (#709), the admission of gotos and of the return (#763), the move cycle (#767); the copied dimensions and scales that V2 points out, derived from a single source (M3 to M8, appendix B: C09 to C13) | HOST still predicts admission outside `ready` (B4 (a), § 4) |
| Storage, USB, sensor outside control | separate tasks and queues; a failed NVS leaves focus usable (#676); the recording, in the USB task (§ 1) | — |
| Bounded queues | `phy.c:667-670`, `store.c:113-114`, the 8 KB log ring (`journal.c:18`); each loss counted (`evq_drop`, `dropped` in `DEBUG`) | — |
| Limits measured, never coded | those of the `0x06`, narrowed by 5 steps (`lens_rx.c:75-76`); a goto outside them is refused (`motion.c:198`), and is not sent if they exclude it at a send of its `0x1D` (#830) | X = 200 approach steps on the 135 (`PROTOCOL.md` § 7) |

## 3. What protects the lens

Three distinct properties: **lens protection** (nothing written, no line driven without its rails, cut on removal),
**correct execution of the move** (arriving where it said), **focuser availability** (returning to service).

| Situation | The board commands | It observes | If the observation is missing | Checked by |
|---|---|---|---|---|
| Plugging in | nothing before insertion is confirmed | the XDETECT contact, debounced | no start | `test_phy` (debounce), `test_session135`; record of 2026-10-19 (firmware 0.9); hot plugging in the trial of the v1.0.0 release (§ 1) |
| Start | logic rail, motor rail at least 50 ms later, lines at least 50 ms later, handshake | LENS_CS, init replies | three `0x01`, soft reset, `recovering`; at the 4th failure, `fault` (`PROTOCOL.md` § 7) | init compared with the trace `4_Firmware/traces/sy135-2026-09-20-astro-normal.txt` (`test_session135`); delays under lag (#689, #691) |
| Move | a `0x1D` within the limits, judged again at each send | position and movement from `0x06`/`0x05` | start seen within 1 s, stillness within 10 s (`motion.c:16-17`), resends, then `stall` and `0x1C`; stillness requires 300 ms of `0x06` with no gap over 100 ms (#830) | `test_session_script`, `test_stop_goto135` |
| Stop | `0x1C` | acknowledgement, stillness | three sends in 4.5 s, then `unconfirmed` | #743, #787 |
| Removal | rails and lines cut in interrupt, outside the session (`phy.c:167-178`, `201-217`) | XDETECT | nothing: the cut depends on the contact alone | logic played in `test_phy`; `phy.c` by reading; duration: the 2 ms debounce (`phy_common.h:83`) plus taking the interrupt, no measurement in the repository; hot removal in the record of 2026-10-19 and in the trial of the v1.0.0 release |
| Silent lens | nothing new | the `0x05`/`0x06` streams | 2 s without one: its data unknown; without both: loss, retry 3 s later, rails kept (`session.c:226-235`, `lost_ms` and `retry_wait_ms` at `:589-590`) | `t_loss`, `t_resume_*` of `test_session_script`; Codex's six failure scenarios (O38) |

`test_session135` checks after each command that no line is driven without both rails (`7_Docs/SUITES.md`, "The
simulated PHY"). What no host test plays (`phy.c`, the real NVS, `host_usb.c` and the recording buffer,
`sensor_board.c`, `led_board.c`, `main.c`) is demonstrated by reading in its header or on the bench (`7_Docs/SUITES.md`,
"What no host test plays"). The only trial on the v1.0 board carried the v1.0.0 release (§ 1); no trial of the
firmware of `main` is known.

## 4. What the trust rests on

**Mechanised checks** (a script fails, in CI, `.gitea/workflows/ci.yml`):

- the allowlist, `test_bench_core`, and `send_guard.sh`, which rejects a copy where another caller transmits;
- **1,638 mutants** (`mutations.txt` 1,537, `mutations_std.txt` 101, recounted at commit `13f5621`; 1,565 at commit
  `0bff024`): each must be killed;
- the 15 C programs replayed under ASan and UBSan, `-Werror` everywhere (`4_Firmware/run.sh`, recounted at commit
  `13f5621`);
- the replay of real traces (`replay`);
- at build, the silent console, the watchdog in panic mode and the UART ISR in IRAM (`4_Firmware/build.sh:17-35`), the
  NVS guard (`nvs_guard.py`, `build.sh:63`);
- the INDI driver built and played under libindi against a fake Pinefeat and a fake Basilisk (`6_Driver/indi/test.sh`).

**Checks that rest on an agent's reading**: expected values written by hand from the reference, never by the code under
test (`7_Docs/SUITES.md`, "Expected values are written by hand"); `PROTOCOL.md` changed in the same commit as the code;
fake lenses that declare what they simplify; demonstrations by reading; the proof, given by each cleanup ticket, that
the compiled code or its tokens do not change; the judges' verdicts.

**The fuzzing bench, outside CI** (`4_Firmware/sim/fuzz/`, `README.md`; the campaign: `RAPPORT.txt`).

- *What it checks.* A gcc bench that draws cases from a seed, replays them identically and reduces those that fail,
  under ASan and UBSan. Its oracles are properties written by hand, never computed by the code under test. F1 (#797):
  the targets called alone (reception, `lens_rx`, `bench_core`, the SHT40, `z` and `:GT#`, the journal, the resume
  memory), 28,824,000 cases and three complete enumerations. F2 (#799): the SESSION facing a rogue lens (frames
  delayed, lost, duplicated, mutated, replayed from an earlier session), 11,600 scenarios. F3 (#801): arbitrary USB
  lines in these scenarios, and a harness that deposits arbitrary commands, 8,000 scenarios, 149,045 lines. F4 (#804):
  libFuzzer on the byte targets and the host line, on the runner, 70,857,070 executions. (`RAPPORT.txt` § 2, § F2.2,
  § F3.2, § F4.3.)
- *What it found.* One defect with an effect, FZ1: a short press of the button, released during lost or short `0x05`
  frames, read as long, rewrites the mark instead of going to it (F2 and F3, § F2.2; V1 § FZ1); fixed by #825. One
  contract gap without effect, FZ2: a frame not read erases two published acknowledgements (F1, § 4); fixed by #819.
  Three internal contracts of `cmd.c` that no host line reaches, among them a write to the 135's flash of a value the
  argument does not name (F3, § F3.6); fixed by #818. Nothing in the HOST layer (§ F3.2); no defect of the audit came
  back; F4, no finding (§ F4.4). The 37 stored cases are kept as regressions (`cases/`, `pass-…`).
- *What it does not cover.* What no host test compiles (`phy.c`, `host_usb.c`, whose USB framing is copied by hand into
  `rogue_host.c`, `sensor_board.c`, `main.c`), the `static` functions, the electrical side and the real time of the
  board; the simulated PHY's queue holds 1,024 events, the board's 32 (§ F2.9); the scenario targets do not run under
  libFuzzer (§ F4.9). A deferred response from the old session during a resume is played, but no oracle judges it:
  `PROTOCOL.md` § 6 accepts it (§ F2.5). **The campaigns judged the code from before M1 to M8** (F1 on `ba4a5b1`, F2
  on `4afa0b1`, F3 on `6449cd0`, F4 on `f094fc2`: § 1, § F2.1, § F3.1, § F4.1); on the fixed code, the M tickets
  replayed the stored cases and the bites of the oracles that link the files they touched (their commit messages), no
  new campaign.
- *How it is replayed.* `bash 4_Firmware/sim/fuzz/fuzz.sh build <out>`, then `replay-all <out>` (each stored case
  twice, outputs compared, expected verdict), `bite <out>` (each fault of `faults.txt`, 122 at commit `13f5621`, must be
  seen by its oracle) or `campaign <out> <target> <seed> <n>`; libFuzzer only on the runner
  (`.gitea/workflows/trial-804-libfuzzer.yml`, started by hand), the replay under the CI's compiler through
  `.gitea/workflows/trial-801-rejeu.yml`. Neither `run.sh` nor `ci.yml` calls it (`7_Docs/SUITES.md`, "The fuzzing
  bench is not the suite"). Replayed for this revision at commit `13f5621`, in the pod (gcc 15.2.0): `replay-all`, 37
  cases, 0 mismatch.

**The closure review and what followed.** Codex read, on 2026-10-26, the 68 production files of commit `f094fc2`,
without running anything. Its conclusion: functional closure is not reached as it stands; C01 and C02 are two paths to
fix before the freeze, C03 to C05 temporal guarantees to decide; 29 findings, not 29 defects (2 to fix, 3 policies, 1
mixed, 5 hardenings, 8 simplifications, 9 to keep, 1 verdict revised) (workshop, `RAPPORT.md`, § Conclusion, § Complément
atelier). V1 (#813, `4_Firmware/verification/V1-defauts-contrats.md`) and V2 (#814, `V2-nettoyages.md`) check each
finding against the code, on `5fc392d`, whose firmware is the one Codex read; V1 reproduces C01 and C02 by execution,
against the fake 135 and the rogue lens (`4_Firmware/sim/fuzz/repro_v1.sh`). After the handling decisions (workshop,
`plans/mitigations-2026-10.md` § 7), M1 to M8 (#825, #818, #819, #830, #833, #822, #823, #824) fix the two defects and
the three policies, document the hardenings and carry out the simplifications; the other findings are kept, each with
its reason. The fate of each: appendix B. Each cleanup carries its proof: the suite, the mutants re-anchored under the
same rule, and, for what only the board compiles, the compiled object identical in the image of the `firmware-build`
job (V2 § 1; the commit messages of the M tickets).

**Code hygiene.** The code's identifiers move to English (#837 for `4_Firmware/`, #838 for `5_App/`), then the comments
(#843 for the firmware, #854 and #860 for the simulation, its tests and the fuzzing bench). The comment standard of
`CLAUDE.md` (§ Conventions, Comments: English, what the code does not say, the present state only, no production meta)
is set by #898, then applied zone by zone: the production firmware (#899), the simulation (#907), the session tests
(#901), the rest of `sim/test` (#902), `5_App` (#909), the CI and the driver's scripts (#910). Each pass proves that,
comments stripped, the code is identical token for token, with the exceptions its ticket names (its commit messages).
At commit `13f5621`, the pass on the fuzzing bench (#915) is not merged.

**Selected demonstrations.**

- **Stop then goto.** Codex reproduces an old `0x1C` sent after a new goto, 14873 acknowledged for a target of 16623
  (O01-O02). #680 fixes the frame order (`t_stop_goto_order`). #730 plays the stop and the goto at 167 phases of a VD
  cycle, judged on the frames sent and on the fake 135's position (`test_stop_goto135.c`): it finds a defect the audit
  had not seen, a goto dropped just after a stop never carried out. #787 fixes it: the `0x1D` waits for the end of the
  stop, and every case ends on its target (`t_stop_wait_q`).
- **Delays under lag.** Codex measures 49, 45, 30 then 0 ms of wait instead of 50 for 1 to 50 ms of lag (O04). #689 and
  #691 count each delay from the actual action; `t_lag_audit` replays the audit's case, 150 ms without a step, and
  requires the lines 50 ms after the motor rail, BODY_CS 15 ms after the lines.
- **Unknown data.** An out-of-domain aperture, an inverted range, limits empty after the margin are published unknown,
  never corrected (#728: `t_aperture_domain`, `t_aperture_inverted`, `t_limits_invalid`).
- **Resume.** After a loss, the board returns to the last position, even if the loss happens during that return
  (`t_restore_recovery`, `t_resume_restoring_loss`).
- **Mark stored.** `ok` only after the write; a failure or the 2 s deadline gives `er store` (#747: `t_mark_stored`,
  `t_mark_store_fail`, `t_mark_deadline`).
- **CUSTOM after an uncertain send (C01).** V1 reproduces a `CUSTOM` ended by the response to another, and the fake
  135's flash written behind `er link bus` (V1 § C01). #818: the PHY says what it wrote (`E_BUS`, nothing;
  `E_BUS_WRITTEN`, may have left, `include/bsk_phy.h`), and a send that may have left locks the channel
  (`er link desync`) like a deadline (`t_custom_bus_now`, `t_custom_bus_held`, `t_custom_bus`; `PROTOCOL.md` § 3.1,
  § 6). V1's reproductions hold since (`4_Firmware/sim/fuzz/README.md`).
- **The response to `js` and the interrupted press (C02, FZ1).** V1 reproduces a `js` left without a response when a
  long press is released in the step that picks up its result; on the board, read and not run, the USB line would stay
  deaf until the restart (V1 § C02). The fuzzing bench finds a press of 0.2 to 0.8 s read as 1 to 3 s, which rewrites
  the mark (V1 § FZ1). #825: `js` always receives its response (`t_mark_c02`); a press whose observation is
  interrupted, a `0x05` without offset 64 or more than 100 ms between two that carry it, is forgotten (`t_btn_lost`).
  The threshold is measured on `7_Docs/E-Mount/traces/195_samyang.txt`, six periods of the `0x05` (the commit message).
- **The closure policies (C03, C05).** A target that has fallen outside the limits is not sent: at the deferred start
  behind a stop, nothing leaves; at a resend, the lens is stopped by a watched `0x1C`; in both cases, `g` returns
  `stall` (#830: `t_c03_wait`, `t_c03_resend`, `t_c03_unknown`). Stillness requires continuous evidence: a gap of
  `0x06` longer than 100 ms resets its 300 ms window, and silence never counts as a stop (#830: `t_still_gap_home`,
  `t_still_gap_arrive`, `t_still_gap_stop`).

**Known limits** (up to date on 2026-11-03, commit `13f5621`):

| Condition | Consequence | Handling | Why accepted | Since `0bff024` |
|---|---|---|---|---|
| FAULT on a rail | counted and logged, nothing is cut (`PROTOCOL.md` § 3, `DEBUG`) | cut decided, not coded | waits for a bench measurement of a held FAULT (O29) | unchanged: neither the fuzzing, nor V1/V2, nor M1 to M8 touch it |
| A defect that crashes every start | restart loop through the watchdog | backlog | the human's decision, 2026-10-23 | unchanged |
| Deferred homing reply (`0x10`) during a resume | can end a request of its type (`PROTOCOL.md` § 6) | left to the bench | judged theoretical; the CUSTOM case is fixed (#789) | F2 played it (a `10 00` from an earlier session replayed by the rogue lens); no oracle judges it, `PROTOCOL.md` § 6 accepts it (`RAPPORT.txt` § F2.5) |
| The 135 stops a few steps from the target (±5) | `f` publishes the position where it stopped | left to Ekos | the human's decision, 2026-10-23 | unchanged; a target that has fallen outside the limits is no longer sent (#830, C03) |
| Three internal contracts without a guard: `vline` (`journal.c:250`), `bsk_txn_held_end` (`txn.c:177`), `session_ack_last` (`session.c:151`) | none reachable | held by their callers, without a guard | the human's decision, 2026-10-24: wait for fuzzing | fuzzing done, none violated: `vline`, unreachable (the longest line, 100 bytes for 320: `RAPPORT.txt` § 3.3); `bsk_txn_held_end`, reached 120 times in F2 and 181 in F3, always at slot 0, its precondition written in `bsk_txn.h` (#830, C07); `session_ack_last`, reached 112 and 41 times, never on an empty queue (§ F2.4, § F3.3). No new decision (workshop, `backlog.md`, Fuzzing) |
| B4 (a): HOST predicts admission outside `ready`, CMD's refusal is not logged | no divergence today | open, not settled | fixing it changes the contract | F3: never seen, over 8,335 command lines outside `READY` and 12,397 in `READY` (`RAPPORT.txt` § F3.4) |
| The firmware of `main` has never run on the board | real behaviour of the audit's fixes, of M1 to M8 and of the recording not observed | trial of the v1.0.0 release done on the v1.0 board (§ 1); the human will repeat the trial with the final firmware | not a choice: waiting for the trial | trial of v1.0.0 done on 2026-11-02; fixed firmware not yet tried |
| The USB-C of the v1.0 board works in one orientation only | flipped, the connector does not reach the host | to be fixed in the next revision of the board | a limit of the board, not of the firmware; its cause, D+ and D- connected to A6 and A7 only, is a hypothesis drawn from the schematic (§ 1) | found in the trial of 2026-11-02 |

## 5. What it says about the fleet

The firmware is produced by **LCARS**, a fleet of **Claude** agents:

- the human decides, and does not code;
- the architect frames each ticket: a result, checkable criteria, a scope;
- the scoper reviews each brief against the code and sends it back if a fact is wrong or a decision is missing;
- the engineer codes;
- two judges judge each delivery: the qualifier, the evidence (do the tests bite?); the reviewer, the deliverable
  against its criteria;
- Codex audits from outside.

Figures from the fleet's register, recorded on 2026-10-23: **351 brief judgements** by the scoper, 192 accepted as
written, 157 sent back (45 %), 2 abandoned; **610 delivery verdicts** on **182 tickets**. The producer does not see
this register and cannot recount them.

A dated fact: the fleet's test-relevance probe returned no verdict for most of the project; the judges measured how
the tests bite through the mutants, by hand.

**Scope.** This case shows that, on a real embedded firmware, this process produced code that is understandable,
testable and correctable: an external audit found two priority defects, each was understood, fixed and locked by a
test, and the sweep written for the check found a third; the closure review found two more (C01, C02), reproduced by
execution then fixed, and the fuzzing bench one defect with an effect (FZ1), fixed likewise. It does not show that all
code from this process will be reliable. Trust rests on the code and its tests, not on its provenance.

## Appendix A — the fate of Codex's register

Mapping from the source material (`plans/rapport-confiance.md` § 6, workshop, commit `0c6111a`). Each ticket can be
checked on `main` by its merge message (`from lcars/issue-<n>-engineer`); the tests cited are in `4_Firmware/sim/test/`.
"Kept": on the auditor's own recommendation (`audit-basilisk-conclusion-qualifiee.md`, § Observations conservées),
unless stated.

| Obs. | Subject | Fate | Ticket, evidence |
|---|---|---|---|
| O01-O02 | old stop after new goto; success off target | fixed | #680 (`t_stop_goto_order`, `t_stop_goto_variants`); sweep #730 (`test_stop_goto135.c`); its finding fixed by #787 (`t_stop_wait_q`) |
| O03 | stop acknowledged before it was sent | fixed | #743 (`t_stop_held`, `t_stop_held_host`) |
| O04 | delays shortened by lag | fixed | #689 (`t_lag_audit`, `t_lag_waits`), #691 (`t_lag_hs_up`, `t_lag_hs_down`) |
| O05-O06 | NVS failure masked; error taken for absence | fixed | #676 (`t_nvs`, `t_restore_store_error`); the error sorting of `store.c` played since by `test_store` (#747) |
| O07 | mark announced before the write | fixed | #747 (`t_mark_stored`, `t_mark_store_fail`, `t_mark_deadline`); a `js` requester replaced before its response, C02, fixed by #825 (appendix B) |
| O08-O11 | inconsistent aperture and limits published | fixed | #728 (`t_aperture_domain`, `t_ring_domain`, `t_aperture_inverted`, `t_limits_invalid`), completed by #776 (`jg` on invalid limits) |
| O12-O13 | old reply taken for the new one | fixed | #783 (`t_custom_late`, `t_custom_desync_kept`, `t_init_not_echo`); CUSTOM abandoned by a loss: #789 (`t_custom_lost`); after an uncertain send, C01: #818 (appendix B) |
| O14 | presence and queue head swapped under saturation | fixed, proven by reading | #738: demonstration at the head of `bsk_phy_poll` (`phy.c`); no test, the simulated PHY has no concurrent producer |
| O15 | lines briefly re-enabled after a cut | kept | known window, written in `phy.c` (`lock_held`, `lines_held`); no pulse measured |
| O16 | USB semaphores not checked | fixed, proven by reading | #734; `host_usb.c` is played by no host test |
| O17 | gesture accumulator not saturated | fixed | #734 (`t_ring_bound`, `t_ring_bound_rest`) |
| O18 | `p0` hold duplicated | fixed | #709 (`t_hold_d2`, `t_hold_session`) |
| O19-O20 | 135 recognition repeated; two admissions | fixed | #763 (mutants in `mutations.txt`, no test added) |
| O21 | repeated predicates | partly fixed | #767 (`t_thirds`); the admission predicted by HOST stays open: B4 (a), never divergent in F3 (§ 4) |
| O22 | two tables of aperture thirds | fixed | #767 (`t_thirds`); a single list since #822 (S01, appendix B: C10) |
| O23 | TXN mutations open to callers | kept | callers disjoint today; their preconditions written in `bsk_txn.h` (#830: C06 to C08) |
| O24 | partial `pair_late`, `tx_wait_us` measures | fixed (documented) | #738: `PROTOCOL.md` § 3 (`DEBUG`) and the comment of `bsk_phy_send` (`phy.c`) say what is counted |
| O25 | step duration unbounded | kept | no UART failure demonstrated |
| O26 | starvation under sustained PHY activity | kept | real load not established |
| O27 | 8-bit log generation | fixed | #734 (`t_gen_wide`) |
| O28 | number wrap-around | fixed | #734 (`t_seq_wrap`) |
| O29 | FAULT without a cut | kept, the human's decision | cut waiting for the bench measurement (§ 4) |
| O30 | watchdog ≠ availability | kept | limit of the conclusion; see the restart loop (§ 4) |
| O31 | F051 already powered | kept | `findings_std.txt`, `stays_powered`; model or firmware, not settled |
| O32 | INDI timeout not global | fixed | #672 (`6_Driver/indi/test/test_driver.py`) |
| O33 | RAM and stacks not measured on target | kept | margins readable through `DEBUG`, and the heap since #841; no shortage established |
| O34 | official suite not run by the auditor | kept | limit of the audit; the suite runs in CI |
| O35 | oracles and firmware share the codec | kept | expected values written by hand; oracles on observable outputs |
| O36-O42, O44 | supported points: serialisation, publication, convergence, state machines, acknowledgements, multiple paths, memory bounds, distinct data | kept | positive results of the audit |
| O43 | application tests outside the firmware | kept | outside the firmware's scope |

## Appendix B — the fate of Codex's closure review

The 29 findings of `CONSTATS.json` (workshop, `relecture/codex-cloture-2026-10-26/`), with Codex's classification:
CORRIGER (fix), POLITIQUE (policy), MIXTE (mixed), DURCIR (harden), SIMPLIFIER (simplify), CONSERVER (keep), REVOIR
(revise) (`RAPPORT.md`, § Index complet des décisions). The check is that of V1 (#813,
`4_Firmware/verification/V1-defauts-contrats.md`) or of V2 (#814, `4_Firmware/verification/V2-nettoyages.md`), by
section; the identifiers R, S, D and FZ are theirs. Each ticket can be checked on `main` by its merge message
(`from lcars/issue-<n>-engineer`): M1 #825, M2 #818, M3 #819, M4 #830, M5 #833, M6 #822, M7 #823, M8 #824. The handling
decisions are in the workshop, `plans/mitigations-2026-10.md` § 7; the tests cited are in `4_Firmware/sim/test/`.
"Kept": nothing changes, for the reason given.

| Finding | Subject | Codex | Fate | Check, ticket, evidence |
|---|---|---|---|---|
| C01 | CUSTOM: an `E_BUS` after the write does not lock the correlation | CORRIGER | fixed | V1 § C01, confirmed by execution; M2 #818: `E_BUS_WRITTEN` locks like a deadline (`t_custom_bus_now`, `t_custom_bus_held`, `t_custom_bus`); `PROTOCOL.md` § 3.1 and § 6 |
| C02 | mark: a `js` requester still alive replaced | CORRIGER | fixed | V1 § C02, confirmed by execution; M1 #825 (`t_mark_c02`) |
| C03 | an admitted target does not carry the validity of its limits | POLITIQUE | fixed, after decision | V1 § C03; M4 #830: the target judged again at each send of its `0x1D` (`t_c03_wait`, `t_c03_wait_unconfirmed`, `t_c03_resend`, `t_c03_unknown`, `t_c03_restore_changed`); `PROTOCOL.md` § 2, lines `f<n>` and `g` |
| C04 | `0x05` expiry: the button and the ring's role survive | MIXTE | button fixed; ring's role kept | V1 § C04 and § FZ1; M1 #825 (`t_btn_lost`, `t_05_short_fields`); the ring's role keeps the policy of `PROTOCOL.md` § 7 |
| C05 | stillness: a `0x06` gap does not reset the window | POLITIQUE | fixed, after decision | V1 § C05; M4 #830 (`t_still_gap_home`, `t_still_gap_arrive`, `t_still_gap_stop`, `t_still_sparse`) |
| C06 | TXN: reply readable apart from its state | DURCIR | documented | V2 § C06; M4 #830 (`bsk_txn.h`, no code changed) |
| C07 | TXN: held slots and WAIT exposed | DURCIR | documented | V2 § C07; M4 #830: the precondition of `bsk_txn_held_end` written in `bsk_txn.h` |
| C08 | TXN: builders wider than their uses | DURCIR | documented, compile-time assertions | V2 § C08; M4 #830 (`init.c`, `session.c`; the compiled code does not change) |
| C09 | dead state and derivable copies | SIMPLIFIER | fixed | V2 § C09 (R01, R02, R03, R04, R07); M3 #819 (R02), M4 #830 (R01, R03, R04, R07) |
| C10 | one aperture scale, two representations | SIMPLIFIER | fixed | V2 § S01; M6 #822: `BSK_APERTURE_THIRDS` (`bsk_session.h`), `t_thirds` |
| C11 | dimensions of the names and of the CUSTOM packet | SIMPLIFIER | fixed | V2 § S02, § S03, § R08; M3 #819 (S02, R08), M2 #818 (S03) |
| C12 | dimensions of the journal | SIMPLIFIER | fixed | V2 § S04, § S05, § S06, § S10, § R09; M5 #833 (`include/bsk_flow.h`, `BSK_JOURNAL_LINE`) |
| C13 | PWM scales and identification of the 135 | SIMPLIFIER | fixed | V2 § S07, § S08, § S09, § S13; M7 #823 (S07 to S09, compiled objects identical), M3 #819 (S13) |
| C14 | public commands and results allow meaningless combinations | DURCIR | fixed; `STORE` kept | V1 § C14, § FZ3 to § FZ5; M2 #818: refusal at the entry, `E_NOCAP`, `E_LIMIT` (`t_cmd_malformed`); `ok && err` of `STORE` never produced |
| C15 | status: a projection, not a second authority | DURCIR | kept, documented | V1 § C15; the meaning of `CAP_LIMITS_REPORTED` written at its declaration (#843, `include/bsk_contract.h:40-42`) |
| C16 | SESSION's public state and private step | CONSERVER | kept | V2 § 7, checked |
| C17 | the PHY lock, the second check | CONSERVER | kept | V2 § 7, checked |
| C18 | held presence, fault and receive generation | CONSERVER | kept | not sampled by V2 (§ 7); its helpers played by `test_phy` and `fuzz_rx` |
| C19 | stream validation, complementary checks | CONSERVER | kept | V2 § 7, checked |
| C20 | preconditions on names, numbers and formats | CONSERVER | kept | V2 § 7, checked; the capacity of a line published by M5 #833 (S10) |
| C21 | persistent copies: global keep withdrawn | REVOIR | nothing to fix under it | V2 § C21: its families handled in their own entries (among them C26 to C29) |
| C22 | NVS and RTC, validation boundaries | CONSERVER | kept | V2 § 7, checked |
| C23 | journal and USB: publication, generation, losses | CONSERVER | kept | not sampled by V2 (§ 7): memory ordering is not proven by reading |
| C24 | sensor and LED: numeric validity | CONSERVER | kept | V2 § 7, checked |
| C25 | build and packaging | CONSERVER | kept | not sampled by V2 (§ 7): the build scripts played by the CI; the warning policy written once, M8 #824 (S12) |
| C26 | LED: the cache of the last duty | SIMPLIFIER | kept, decision | V2 § C26; removing it would add 100 calls per second to the driver, with no proof possible off the board (`plans/mitigations-2026-10.md` § 7) |
| C27 | LED: keep only the past it reads | SIMPLIFIER | fixed | V2 § C27; M7 #823: `d` goes from 208 to 80 bytes (`test_led`) |
| C28 | periodic frames: business mirrors | SIMPLIFIER | kept, decision | V2 § C28: output registers, a single writer; their builders bounded by C08 (`plans/mitigations-2026-10.md` § 7) |
| C29 | Moonlite: fallback to a historical position | POLITIQUE | kept, the human's decision | V1 § C29; closed by the human on 2026-10-27: Moonlite served as any existing client speaks it, with no "unknown" form (`plans/mitigations-2026-10.md` § 7); `PROTOCOL.md` § 4 unchanged |
