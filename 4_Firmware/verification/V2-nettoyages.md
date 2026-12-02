# V2 — the clean-ups and sources of truth reported by Codex, verified against the code

[Français](V2-nettoyages.fr.md)

**Date** : 2026-10-27
**Dernière révision** : 2026-10-27
**Statut** : active — verification, no fix; material for the correction tickets (phase M of the workshop plan `plans/mitigations-2026-10.md`)
**Référencé par** : ticket #814 (V2); the correction tickets that will come out of it

## 1. Base, method, vocabulary

**Base.** The head of `main`, `5fc392d`. The firmware there is identical to the one Codex read, `f094fc2`:
`git diff f094fc2 5fc392d -- 4_Firmware/components 4_Firmware/include 4_Firmware/main` is empty. This report changes
no other file: every `file:line` cited therefore holds on the PR's base as on its head. Paths are relative
to `4_Firmware/` unless stated otherwise.

**What was read.** Codex's audit report (workshop `relecture/codex-audit-firmware-2026-10-26/`, § 3 to 6) and its closure
pass (workshop `relecture/codex-cloture-2026-10-26/`: `RAPPORT.md`, `REEXAMEN_COPIES.md`, `INVENTAIRE_COPIES.csv`).
Each finding was checked against the source code, its callers (`grep` over `components/`, `include/`, `main/` and `sim/`),
the mutants (`sim/test/mutations.txt`, `sim/test/mutations_std.txt`), the faults of the fuzzing bench (`sim/fuzz/faults.txt`)
and its harnesses. Codex's line numbers were rechecked one by one; those that do not fall right are flagged
in the entry.

**What was measured.** A trial on the runner (run 3234, trial workflow removed before delivery), in the image of the
`firmware-build` job (`espressif/idf:v5.3.2`, `riscv32-esp-elf-gcc` 13.2.0): `bash 4_Firmware/build.sh`, then `nm -S` on our
objects, `nm` on the final ELF, `sizeof` on the target ABI (`-march=rv32imc_zicsr_zifencei -mabi=ilp32`), and the
SDK's LEDC enumerations. The sizes from `nm` are given here in decimal. **The delivered firmware is compiled with `-Og`**
(no optimisation option in `sdkconfig.defaults*`: the ESP-IDF default; `-Og` on the 863 units of
`compile_commands.json`), with `-ffunction-sections -fdata-sections`: what follows holds for that build. The detail is in
§ 8. **No time was measured**: there is no board here, and a time taken on the host says nothing about the ESP32-C3.

**Verdicts.** *Confirmed*: the code says what Codex says. *Partial*: the fact is true but part of the statement or of
its scope is not (said in the entry). *Refuted*: the code does not say what Codex says.

**Actions.** *Fix*: a correction ticket can start from the facts established here. *Document*: the code stays,
its comment or its contract changes. *Keep*: nothing changes, with the reason. *Submit to the human*: a decision
is missing that neither the code nor this report takes; it is named. Codex's classifications ("optional", "keep")
are not adopted as a matter of course: the human's rule, a duplicated source of truth is dealt with when it is reported, and
"a minor seen is a defect" (`CLAUDE.md`, § Doctrine) apply to each entry.

**The base proof of a pure clean-up**, cited in the entries under the name "standard proof": `bash 4_Firmware/run.sh`
green (the suite, mutants included: `sim/test/mutants.sh` is run there), each mutant whose `-` text changes re-anchored **with
the same `=` rule** and killed by the same program, and, for a file that a bench harness links, `fuzz.sh replay-all` and
`fuzz.sh bite <harness>` on the harnesses that link it (`sim/fuzz/README.md`, § The commands). For code that only the
board compiles (`*_board.c`, `phy.c`, `host_usb.c`, `main.c`, the `CMakeLists.txt`; `store.c`, for its part, is compiled by
`test_store`, `sim/test/programmes.sh:36`), no host test runs it:
the proof of a clean-up that changes only constant expressions is **the identical compiled object** (`objdump -d` and
`objdump -s` of the `.c.obj` before and after, in the image of the `firmware-build` job), plus the green build.

## 2. Summary

| ID | Subject | Verdict | Proposed action |
|---|---|---|---|
| R01 | `x.now` of TRANSACTION | confirmed | fix |
| R02 | `have07` | confirmed | fix |
| R03 | `in.samyang` | confirmed | fix |
| R04 | `rs_mark` | confirmed | fix |
| R05 | `ack()` relay | confirmed | fix |
| R06 | return value of `command()` | confirmed | fix |
| R07 | second `s.now = e.t_us` | confirmed | fix |
| R08 | genericity of `name_3f()` | confirmed | fix, after S02 |
| R09 | hexadecimal chunks of the log | confirmed | fix (formatting only) |
| S01 | aperture scale | confirmed | fix |
| S02 | length of the names | confirmed | fix |
| S03 | CUSTOM format 3 + 16 = 19 | confirmed | fix, without touching `bench_core` |
| S04 | `LEN04`, `LEN06` | confirmed | fix; the place of the layout contract to be submitted to the human |
| S05 | the log's direction table | confirmed | fix |
| S06 | `N_REF` | confirmed | fix |
| S07 | resolution and maximum of the LED | confirmed | fix |
| S08 | resolution and steps of the VD | confirmed | fix |
| S09 | `L(pct)` and `BSK_LED_FULL` | confirmed | fix |
| S10 | log line 320 / 600 | confirmed | fix |
| S11 | names of the tasks `phy`, `store` | confirmed | fix (macro), to be confirmed by the human |
| S12 | CMake warning policy ×6 | confirmed | fix |
| S13 | `LT2_135` and the `8` of the list | confirmed | fix |
| S14 | numbers of attempts | partial | submit to the human |
| S15 | period and staleness of the sensor | partial | submit to the human (assertion proposed) |
| O01 | two copies of the parameters | confirmed, measured | keep |
| O02 | the LED's complete snapshot | confirmed, measured | fix (through C27) |
| O03 | work repeated with an equal value | confirmed; gain not concluded | keep |
| O04 | `memset` of the snapshot | confirmed, measured | keep |
| O05 | functions with no embedded caller | confirmed, measured (absent from the image) | keep |
| O06 | reserved values | confirmed | keep |
| C06 | TXN: reply read after `ack` | confirmed | document |
| C07 | TXN: held slots, WAIT | confirmed | document |
| C08 | TXN: constructors wider than their uses | confirmed | document and compile-time assertions |
| C09 | = R01, R02, R03, R04, R07 | — | see those entries |
| C10 | = S01 | — | see S01 |
| C11 | = S02, S03 (and R08) | — | see those entries |
| C12 | = S04, S05, S06, S10 (and R09) | — | see those entries |
| C13 | = S07, S08, S09, S13 | — | see those entries |
| C21 | the re-examination of the copies | confirmed (a count inconsistency on Codex's side) | nothing to fix in the firmware under C21 |
| C26 | the LED's `duty` cache | confirmed; effect on the board not concluded | submit to the human |
| C27 | the LED keeps only the past it reads | confirmed, measured | fix |
| C28 | mirrors of the periodic frames | partial | submit to the human, recommendation: keep |

## 3. Removals and simplifications (R01 to R09)

### R01 — `x.now` of TRANSACTION

**Verdict: confirmed.** The field is declared at `components/txn/txn.c:78` (Codex says `:80`, which is `late`). It is read
only at `components/txn/txn.c:153`, in `at()` (`:151`), in order to be rewritten; `at()` is called at `:158`
(`bsk_txn_request`), `:322` (`bsk_txn_on_event`) and `:343` (`bsk_txn_tick`). No other occurrence of `x.now` in
`components/`, `sim/*.c` or `sim/test/*.c`.

- **Invariant that makes the removal safe**: no deadline computation, no transmission, no result reads `x.now`;
  the useful instants are the arguments (`now_us`), the deadlines (`x.deadline`, `x.at03`, `x.at04`) and `x.real`
  (`:79`, read by `on_time()`, `:255`), which **stays**.
- **Readers**: none, apart from `at()`.
- **Tests**: no test reads `x.now` (static). **Mutants**: two replacements use it,
  `sim/test/mutations.txt:5992` (`release(x.now)`, rule: the stopped loop sends what was waiting for the 0x04) and
  `sim/test/mutations.txt:6350` (`d = x.now > due ? …`, rule R2: the window judged against the instant received). Only their
  `+` text changes; they are to be reworded keeping their rule, for example `release(x.real)` for the first and
  `uint64_t d = 0;` (always on time, the very consequence of the violated rule R2) for the second — up to the ticket to choose them
  and to show that they stay killed by `test_session_script`. **Fuzzing**: no harness reads `x.now`; no fault of
  `sim/fuzz/faults.txt` names it.
- **Proof to require**: the standard proof; the two reworded mutants killed, `t_txn_cancel`, `t_custom_held_abort` and
  `t_pair_late` green; `fuzz.sh replay-all`.
- **Action: fix.**

### R02 — `have07`

**Verdict: confirmed.** Declared at `components/session/lens_rx.h:18`, written at `components/session/lens_rx.c:138` (and reset
to zero by the `memset` of `lens_rx_forget`, `:33`). No read in `components/`, `include/` or `main/`. The
recognition reads `lens_type2` (`components/session/init.c:70`, `:72`), the mark's key `have_id` and `id`.

- **Invariant**: `have07` true if and only if the init's reply to the 0x07 was at least 12 bytes long; this fact has
  no production consumer. `lens_type2` is 0 without it, and 0 already means "unknown" to its readers
  (`components/session/session.c:710`, `lens_id_product` "0 without it").
- **Readers**: the fuzzing bench only, `sim/fuzz/fuzz_lens_rx.c`: the texts of the properties `:41-44`, the
  `C_FLAGS05` check `:88-91` ("have07 implies have_id, lens_type2 at 0 without have07"), the `C_ID` check
  `:156-159`, the final trace `:194-196`. `sim/fuzz/RAPPORT.txt:519` cites it in a historical trace, which stays as it is.
- **Tests, mutants, faults**: no test of `sim/test`, no mutant, no fault of `faults.txt` names it.
- **What must be reworded**: `C_FLAGS05` becomes "`lens_type2` non-zero implies `have_id`"; `C_ID` keeps the
  comparison of `have_id`, `id` and `lens_type2` before and after a 0x07 outside the init. The property loses only what
  `have07` added with no reader.
- **Proof to require**: the standard proof; `fuzz.sh bite <out> fuzz_lens_rx` (the faults `P4 identity`, `P4 flags05`
  must still bite) and `fuzz.sh replay-all`.
- **Action: fix.**

### R03 — `in.samyang`

**Verdict: confirmed.** Declared at `components/session/init.c:55`, assigned together with `in.lens` at `:71-72`, in
`init_recognize()` only; zero with `in` (`:232`), and `BSK_BENCH_OTHER` is 0 (`include/bsk_bench_core.h:33`).
Hence `in.samyang == (in.lens != BSK_BENCH_OTHER)` in every reachable state.

- **Readers**: `components/session/init.c:85` (`body08_flags`), `:192` (the log line `* std … samyang=`), `:213` (the loop
  started with the 0x10). None outside `init.c`.
- **Mutants to re-anchor** (`-` texts that contain `in.samyang`): `sim/test/mutations.txt:684`, `:712`, `:717`, `:4872`,
  `:4877`, `:4882`, `:5502`, `:5507`, `:5512`, and `sim/test/mutations_std.txt:598`. **Fuzzing**: `fuzz_session` wraps
  `bsk_txn_samyang` (`sim/test/programmes.sh:83`), which receives `in.lens`, unchanged.
- **Proof to require**: the standard proof, the ten re-anchored mutants killed; `t_cold_start`, `t_name_3f`, `t_custom_others`
  and the standard suite (`test_std`) green; `fuzz.sh replay-all`.
- **Action: fix** (a named predicate on `in.lens`, no second stored value).

### R04 — `rs_mark`

**Verdict: confirmed.** `components/session/restore.c:34`; written at `:147` (`s.m.position`), read only at `:177`.

- **Invariant**: `s.m` is written only at `components/session/restore.c:120`, in `restore_plan()`, called only by
  `boot_decide()` (`components/session/session.c:318`), itself only from the `S_MARK` step
  (`components/session/session.c:443`, `:511`). During RESTORING the step is `S_WATCH` (`components/session/session.c:324`,
  `:273`): `s.m.position` does not change between `restore_start()` and the end of the return.
- **Readers**: `restore_track()` (`:177`). To keep: `rs_via` (changes at the first leg), `rs_key`, `rs_fmin`, `rs_fmax`
  (the reference of the start, `changed()`, `:157-162`).
- **Mutants**: `sim/test/mutations.txt:3466` (`-` text with `s.rs_mark`). **Fuzzing**: no harness reads it.
- **Proof to require**: the standard proof; the return tests (direct, overshoot, target reached, `changed`, q, loss
  during the return: `test_session_script`, `test_session135`); `fuzz.sh replay-all` (`fuzz_session`, `fuzz_rtc`).
- **Action: fix.**

### R05 — the relay `ack()` → `session_ack()`

**Verdict: confirmed.** `components/session/session.c:147-155` (`ack`), `:158` (`session_ack`, which only calls it);
`ack` has no other caller. **Measurement** (run 3234, `-Og`): the two functions exist separately in
`session.c.obj`, `session_ack` is 18 bytes of code: the relay is not removed by the compiler in this build.

- **Invariant**: a single caller, in the same translation unit; no module boundary.
- **Readers**: `session_ack` is called by `components/session/cmd.c` and `components/session/motion.c:76`. The
  `-Wl,--wrap=session_ack` of `fuzz_session`, `fuzz_host` and of a third harness (`sim/test/programmes.sh:83`, `:91`,
  `:102`) wraps only the calls from another unit: it sees the same point of passage if the body moves into
  `session_ack`.
- **Mutants to re-anchor**: `sim/test/mutations.txt:1464` and `:1469` name the function `ack`; their `-` text is
  unchanged, the function of the block header becomes `session_ack`. To keep: the full queue (`:149-152`), defended by the
  mutant `:1469` (`t_acks`).
- **Proof to require**: the standard proof; `t_acks`; `fuzz.sh replay-all` (the harnesses that wrap `session_ack`).
- **Action: fix.**

### R06 — the return value of `command()`

**Verdict: confirmed.** `components/host/host.c:208-214` returns a `bsk_ack_t`; its five calls ignore it:
`:348`, `:404`, `:409`, `:427`, `:462`. `deposit()` (`:181`) keeps its return value, read by `command()` and by other paths
(`:821`). **Measurement**: `command` is a 78-byte function of `host.c.obj` at `-Og`, which returns a
12-byte structure by value; the gain of a `void` was not measured.

- **Readers of the return value**: none. **Mutants**: no block is anchored in `command`. **Fuzzing**: `fuzz_host` and
  `fuzz_line` compile `host.c`; no fault touches `command`.
- **Proof to require**: the standard proof; `test_host`, `test_host135`; `fuzz.sh replay-all`.
- **Action: fix.**

### R07 — the second `if (e.t_us > s.now) s.now = e.t_us`

**Verdict: confirmed.** `components/session/session.c:673-674`. `run(t)` (`:548-558`) leaves its loop only through
`break` and ends with `if (t > s.now) s.now = t` (`:557`); `s.now` is written only at `:555`, `:557` and `:674`, always
upwards. On return from `run(e.t_us)`, `s.now >= e.t_us`: line `:674` cannot change anything. A single task
(`include/bsk_session.h:15`).

- **Readers**: the line has no effect; what reads `s.now` afterwards (`on_event`) reads it unchanged.
- **Mutants**: no `-` text contains the line. The ten blocks anchored in `bsk_session_step` keep their text.
- **Proof to require**: the standard proof; `t_lag_audit`, `t_lag_waits`, `t_step_bound`; `fuzz.sh replay-all`
  (`fuzz_session`, `fuzz_rtc`).
- **Action: fix.** Do not touch `s.real`, read by `acted()` (`components/session/session.c:178`), from which
  `settle()` counts its delays (`:192`): the real time of the actions, distinct from the historical time (§ 6 of the audit).

### R08 — the genericity of `name_3f()`

**Verdict: confirmed.** `components/session/lens_rx.c:147-159`, a single call, `:161`, with `pub.name` and `sizeof
pub.name` (65, `components/session/lens_rx.h:52`). The loop `:151` bounds `i - NAME_OFF` to `NAME_MAX` (64, `:146`), so
`k <= 64 < 65`: `k >= out_size` (`:155`) is false for this single call. `i` starts at `NAME_OFF` and does not decrease:
`i > NAME_OFF ? i - NAME_OFF : 0` (`:153`) equals `i - NAME_OFF`.

- **Invariant**: `NAME_MAX < sizeof pub.name`, which a compile-time assertion states better than a run-time guard. This
  relation is that of S02: deal with it first.
- **To keep**: length received, characters 0x20..0x7E, double quote refused, stop at NUL, trailing spaces, empty name
  (data from the lens).
- **Mutants**: no block is anchored in `name_3f` (none of its guards is defended by a mutant). **Fuzzing**:
  the `C_NAME` property of `sim/fuzz/fuzz_lens_rx.c` (its oracle written by hand, `:95`, `k > 64`) and the fault
  `sim/fuzz/fautes.txt:43-45` (`P4 name`), whose `-` text is in the loop of `name_3f` and must remain findable
  once.
- **Proof to require**: the standard proof; `t_name_3f`; `fuzz.sh bite <out> fuzz_lens_rx` (`P4 name` still bites) and
  `fuzz.sh replay-all`.
- **Action: fix, after S02.**

### R09 — the formatting of the log's hexadecimal chunks

**Verdict: confirmed.** The same two statements (the marker `+<off>/<n>#<id>` then `" %02X"` per byte) are written
twice: `components/journal/journal.c:311-314` in `hex_lines()` and `:379-382` in the whole-frame branch of
`frame_all()` (Codex cites `:304-315` and `:377-383`, the two bodies). The marker is a **contractual** form:
`7_Docs/PROTOCOL.md:149`. Two writers of one format of the contract: that is a duplicated source of truth.

- **What the fix must not merge**: the cap and the partial losses of `hex_lines()` (`:315-327`, ticket
  #405), the references and the forgetting of `frame_all()` (`:368-372`, `:384-389`). Only the formatting of a chunk, which returns
  its length, is common.
- **Mutants**: three `-` texts contain the marker line, `sim/test/mutations.txt:1608`, `:1690` and
  `sim/test/mutations_std.txt:581`; they change if the call to the helper replaces it. 7 blocks are anchored in `hex_lines`,
  12 in `frame_all` (1 of them from `mutations_std.txt`); their other texts do not change if the shape of the loops stays.
  The `+` text of `sim/test/mutations.txt:6027` copies the formatting without naming it: it stays compilable.
- **Fuzzing**: `fuzz_journal` (`fuzz.sh enum`; faults `sim/fuzz/fautes.txt:110-115`).
- **Proof to require**: the standard proof; `test_journal` (chunks, `* lost`, LOG ALL) and the reconstruction of the traces
  (`sim/test/jdecode.c`); `fuzz.sh enum` and `fuzz.sh bite <out> fuzz_journal`.
- **Action: fix**, the formatting only.

## 4. Sources of truth (S01 to S15)

### S01 — the aperture scale

**Verdict: confirmed.** Two tables of 34 stops: `THIRDS` in codes, `components/session/ring.c:32-34`, and `thirds` in
f/×10, `components/host/host.c:277-278`. Recomputed here, `round(256 × (2·log2(f/10) + 16))` over the 34 values of
`host.c` gives exactly the 34 codes of `ring.c`.

- **Sites**: `ring.c:32` (the nearest stop in codes, the ring, `ring.c:89`); `host.c:277` (the usual name of an
  aperture read back, `fnum_x10_from_ap_code`, `host.c:279-290`).
- **A fact Codex does not state**: the two tables are **already checked stop by stop** against a list written by hand,
  `SCALE` of `sim/test/test_session_script.c:3382` (code, usual name, probe), by `t_thirds` (`:3419`): a divergence
  turns the suite red today. The duplication remains maintenance in two places.
- **Natural owner**: the scale in codes is the command's (SESSION, `ring.c`); HOST already depends on
  SESSION (`components/host/CMakeLists.txt`, `PRIV_REQUIRES session`). A table of pairs `{code, fnum_x10}` in
  SESSION, exported by its public header, creates no new dependency. No floating point in the ring.
- **Not derived**: `SCALE` of `t_thirds`, which stays written by hand.
- **Mutants to re-anchor**: four blocks mutate the tables themselves, `sim/test/mutations.txt:7877`, `:7882` (`ring.c`,
  first and last stop) and `:7887`, `:7892` (`host.c`); two `-` texts name `THIRDS` or `N_THIRDS`
  (`sim/test/mutations.txt:3000`, `:3005`, killed by `t_ring_aperture`). The first four are killed by `t_thirds`: the
  single table must keep one mutant per falsified stop on each side (code and f/×10).
- **Proof to require**: the standard proof; `t_thirds` unchanged and green.
- **Action: fix.**

### S02 — the length of lens names

**Verdict: confirmed.** Three arrays of 65: `include/bsk_contract.h:147` (`lens_name`),
`components/session/lens_rx.h:52` (`name`), `components/host/host.c:46` (`pos_name`); the limit 64,
`components/session/lens_rx.c:146`. Two copies take the size of their destination and assume equality:
`components/session/session.c:716` and `components/host/host.c:113`.

- **Readers**: `init_recognize()` (`components/session/init.c:69`), the snapshot, `keep_position()` and `identity()` of
  HOST (`host.c:104-114`, `:247-254`), not the LED.
- **Natural owner**: the contract, `include/bsk_contract.h` (the published type `bsk_status_t` is there; `lens_rx.c`
  already includes it): a capacity, NUL included, from which `NAME_MAX` is deduced.
- **Not derived**: the ExifTool table (`components/host/lens_names.c`, generated, another origin), the oracle `k > 64` of
  `sim/fuzz/fuzz_lens_rx.c:95`, the buffer of `sim/test/test_std.c:85` (a name of the fake lens).
- **Mutants**: the `-` texts of `sim/test/mutations.txt:970` (`sizeof st->lens_name`), `:4603`, `:4618`, `:4623`
  (`h.pos_name`) stay findable if the field names do not change; only the type of the declaration changes.
- **Proof to require**: the standard proof; the identical compiled object for `host.c`, `session.c`, `lens_rx.c` (the
  expressions are constant); `fuzz.sh bite <out> fuzz_lens_rx`.
- **Action: fix.**

### S03 — the CUSTOM format: header 3, data 16, message 19

**Verdict: confirmed.** `BSK_CUSTOM_DATA` (16), `include/bsk_session.h:136`; the request of 19,
`components/session/cmd.c:176`; the reply judged on 19, `:221`; the data copied from offset 3, `:224`; the
buffer `cu.data[BSK_CUSTOM_DATA]`, `:40`.

- **Natural owner**: `cmd.c`, sole constructor of the service message and sole reader of its reply; the header
  (3) and the size (3 + 16) are named there, `BSK_CUSTOM_DATA` remaining the public part.
- **Not derived**: the size 19 of the 0x40 in the allowlist, `components/bench_core/bench_core.c:86`
  (`listed_size`) — a rule of the wire, independent, which must be able to catch an error of the constructor; and the expectations
  of `test_bench_core`.
- **Mutants**: `-` texts that contain `19` or `msg + 3`: `sim/test/mutations.txt:5585`, `:5592`, `:5627`, `:5632`.
- **Proof to require**: the standard proof (these four mutants re-anchored and killed: `t_custom`, short reply); the object
  `cmd.c.obj` identical; `test_bench_core` unchanged.
- **Action: fix, without touching `bench_core`.**

### S04 — the log's `LEN04` and `LEN06`

**Verdict: confirmed.** `components/journal/journal.c:35` (`LEN04` 14) and `:36` (`LEN06` 40). 14 is
`BSK_TXN_LOOP04_LEN`, `include/bsk_txn.h:106`; 40 is also `LEN06` of `components/session/lens_rx.c:15` (the offset of the
acknowledgements behind the 0x06).

- **Readers**: `periodic_tx()` and `periodic_rx()` (`journal.c:288`, `:294`, what is kept silent under LOG ON); the search
  for acknowledgements (`lens_rx.c:88`).
- **Natural owners**: for 14, TRANSACTION, which builds the 0x04 (`bsk_txn.h:106`); but the log is called
  by TRANSACTION (`txn.c:95-96`) and does not include its header: including it for one macro makes a dependency go upwards.
  For 40, neither of the two units: the length of the 0x06 follows the layout that the init requests with its 0x0A
  (`components/session/init.c:28`, and `components/journal/journal.c:362`, "after a 0x0A (the layout of the 0x05
  and of the 0x06 changes)"; `components/txn/txn.c:27-28`). A small header for the stream layout, under `include/`, included
  by the SESSION and the log, would be that owner.
- **Not derived**: the size 14 of the 0x04 in `listed_size` (`components/bench_core/bench_core.c:83`), an independent rule of the wire;
  the expectations of `test_journal`.
- **Mutants**: `sim/test/mutations.txt:1277` (`LEN06` 40 → 42 in `lens_rx.c`) and the blocks `:1543-1574`
  (`periodic_rx`, `periodic_tx`, `-` texts with `LEN06`, `LEN04`): to re-anchor if the names change.
- **Missing decision**: the place of this layout contract (a new header, or `bsk_phy.h`). It is an architecture
  choice to be made once; it does not invalidate the finding.
- **Proof to require**: the standard proof; identical objects; `fuzz.sh bite` on `fuzz_journal` and `fuzz_lens_rx`.
- **Action: fix; the place of the contract submitted to the human.**

### S05 — the log's direction table

**Verdict: confirmed.** `components/journal/journal.c:500` (`d`) and `:512` (`DIR`), both `{"unknown", "inc",
"dec"}` in the order of `bsk_approach_t` (`include/bsk_mark.h:18-20`).

- **Natural owner**: a private table of `journal.c`, indexed by the values of the enumeration (designated
  initialisers).
- **Mutants to re-anchor**: `sim/test/mutations.txt:3362` (`d[]`), `:3542`, `:3547`, `:7336`, `:7341` (`DIR`).
- **Proof to require**: the standard proof (these five mutants re-anchored and killed by `test_journal`); `fuzz.sh enum`.
- **Action: fix.**

### S06 — `N_REF`

**Verdict: confirmed.** `components/journal/journal.c:39` (5), `:52` (`KEYS[N_REF]`, five initialisers), `:78`
(`ref[N_REF]`). An initialiser removed would leave an entry `{false, 0x00}` with no compilation error.

- **Fix**: `KEYS[]` without a size, `N_REF` by `sizeof`. **Mutants**: no `-` text contains `N_REF` or `KEYS[`.
- **Proof to require**: the standard proof; object `journal.c.obj` identical.
- **Action: fix.**

### S07 — the resolution and the maximum of the LED's PWM

**Verdict: confirmed.** `components/led/led_board.c:34` (`LEDC_TIMER_14_BIT`) and `:36` (`(1u << 14) - 1u`).
**Measurement** (SDK of run 3234): `LEDC_TIMER_1_BIT = 1` then consecutive values, `LEDC_TIMER_14_BIT` is 14
(`hal/include/hal/ledc_types.h:108`, `:121` of ESP-IDF 5.3.2); `(1u << LED_RES) - 1u` is therefore exact.

- **Reader**: `put()`, `led_board.c:44`.
- **Tests**: none (`led_board.c` is board only, `led_board.c:4`); no mutant, no fault.
- **Proof to require**: the build; the object `led_board.c.obj` identical.
- **Action: fix.**

### S08 — the resolution and the number of steps of the VD

**Verdict: confirmed.** `components/phy/phy.c:88` (`LEDC_TIMER_13_BIT`, which is 13, `ledc_types.h:120`) and the
literal 8192 twice, `:613-614` (the low duration of the VD).

- **Tests**: none (`phy.c` is board only); no mutant.
- **Proof to require**: the build; the object `phy.c.obj` identical.
- **Action: fix.**

### S09 — `L(pct)` and `BSK_LED_FULL`

**Verdict: confirmed.** `include/bsk_led.h:21` (`BSK_LED_FULL` 10000u), `components/led/led.c:14`
(`L(pct) ((pct) * 100)`); `led_board.c:44` divides by `BSK_LED_FULL`.

- **Mind the type**: `BSK_LED_FULL` is unsigned; `L()` feeds `int16_t` (`seg_t`, `led.c:19`) and `int32_t`
  computations (`level`, `fault`): the expression must stay signed (for example `(pct) * (int32_t)(BSK_LED_FULL / 100u)`).
- **Mutants**: the 16 blocks anchored outside any function in `led.c` (tables, macros, `L(…)` in their texts) stay
  findable if the name `L` stays.
- **Proof to require**: the standard proof (`test_led`); object `led.c.obj` identical.
- **Action: fix.**

### S10 — the log line, 320 at the producer, 600 at the consumer

**Verdict: confirmed.** `components/journal/journal.c:37` (`LINE_MAX` 320); `components/host/host_usb.c:51`
(`JOURNAL_LINE` 600) and `:164` (the buffer). `bsk_journal_take()` truncates to `cap` and consumes the whole entry
(`journal.c:155-158`). **Measurement**: the buffer `b` of `journal_task` is 600 bytes of `.bss` (run 3234); at 320,
280 bytes of `.bss` less (static, not stack).

- **Producers**: `vline()` (`journal.c:252-257`, buffer `LINE_MAX`), `hex_lines()` and `frame_all()` (bounded by
  `PRE_FITS`, `:48`), `diff_line()` (`:347`, bound `w + 8 >= cap` at `:353`), the `* lost` line (`m[24]`, `:131`). No line
  exceeds 319 bytes. The executed proof already exists: `fuzz.sh enum` of `fuzz_journal` enumerates the formats at their
  bounds under ASan, and the fault `sim/fuzz/fautes.txt:111-113` (the buffer of `vline` reduced to 64) makes it bite.
- **Natural owner**: the log; a capacity published in `include/bsk_journal.h`, which `host_usb.c` already includes.
- **Proof to require**: the build; `fuzz.sh enum` and `fuzz.sh bite <out> fuzz_journal`; the standard proof
  (`test_journal`).
- **Action: fix.**

### S11 — the names of the tasks `phy` and `store`

**Verdict: confirmed.** Created under `"phy"` (`components/phy/phy.c:854`) and `"store"`
(`components/store/store.c:129`), looked up by these strings at `components/host/host_usb.c:201`, `MUST` at `:202`.

- **What a forgotten rename costs**: `bsk_host_stacks()` is called only by `DEBUG` (`components/host/host.c:686`);
  the `MUST` (`abort()`) then restarts the board at the first `DEBUG`, not at start-up, and the session in progress with it. No host test sees it
  (`host_usb.c` is board only; the tests link `sim/stacks_sim.c`).
- **Intention to respect**: the comment `host_usb.c:194-195` ruled out **widening the headers**, "which the simulated PHY and
  store also implement". A name macro (`#define`) in `include/bsk_phy.h` and `include/bsk_store.h`
  adds nothing to implement for the simulated doubles; an accessor would.
- **Proof to require**: the build; the identical objects (same strings); `test_store` green; a `DEBUG` on the board, if
  there is one.
- **Action: fix with a name macro, to be confirmed by the human** (the comment `:194` is an earlier
  decision).

### S12 — the warning policy, copied six times

**Verdict: confirmed.** The same line `target_compile_options(… -Wextra -Wconversion -Wshadow -Werror=extra
-Werror=conversion -Werror=shadow)` and the same comment in `components/host/CMakeLists.txt:16`,
`components/led/CMakeLists.txt:16`, `components/phy/CMakeLists.txt:16`, `components/sensor/CMakeLists.txt:18`,
`components/store/CMakeLists.txt:15`, `main/CMakeLists.txt:12`.

- **A fact useful to the ticket**: the scope is a decision (commit `7f11b00`, ticket #539, audit M9): "the components
  that only ESP-IDF compiles". `session`, `txn`, `journal`, `bench_core` do not get it; the host suite compiles them with
  `-std=c11 -Wall -Wextra -Wpedantic -Werror` (`run.sh:56`), **without** `-Wconversion` or `-Wshadow`. The fix must
  not extend the policy silently; extending it would be another ticket.
- **Natural owner**: a CMake function local to the project, applied to the same six components; not a global
  ESP-IDF setting; the `hal/gpio_ll.h` exception of `phy.c` stays where it is.
- **Proof to require**: the build; the options of each unit identical before and after (`compile_commands.json`);
  as in ticket #539, a warning injected into each component still makes the build fail on the runner.
- **Action: fix.**

### S13 — `LT2_135` and the `8` of the list

**Verdict: confirmed.** `components/session/init.c:17` (`LT2_135` 8u) and `:67` (the list, which writes `8`).

- **Mutants**: `sim/test/mutations.txt:955` (the list without 8) is to be re-anchored; `:5575` (`LT2_135` 8u → 9u) changes
  scope: it will also change the list. The 135 of `t_custom` stays recognised by its name, declared `SAMYANG` and not
  `SAMYANG135`, hence refused: the mutant should stay killed; up to the ticket to show it.
- **Proof to require**: the standard proof; object `init.c.obj` identical.
- **Action: fix.**

### S14 — the numbers of attempts

**Verdict: partial.** Three constants are 3: `TRIES01` (`components/session/init.c:15`, the attempts of the 0x01),
`SENDS` (`init.c:16`, "a one-off message, three sends in total at most (decision of the human)") and `SENDS`
(`components/session/motion.c:22`, "decision of the human: three sends of the 0x1D (and of the 0x1C) in total at most").
`TRIES01` is another rule, written as such (`init.c:133`, "the 0x01 and the soft reset have their own attempts").
The two `SENDS` invoke a decision of the human in similar terms; the code does not say whether it is **one** rule.

- **Mutants**: `sim/test/mutations.txt:3947` (`SENDS` of `init.c`) and `:3999` (`SENDS` of `motion.c`), plus `:2454`,
  `:2459` (`TRIES01`). Unifying the two `SENDS` would make `:3947` and `:3999` identical (same mutation, same text):
  `SUITES.md` keeps only one of them.
- **Missing decision**: is "three sends at most for any one-off message" a single rule?
- **Action: submit to the human.** If so, a constant shared by `init.c` and `motion.c`; otherwise, nothing.

### S15 — the period and the staleness of the sensor

**Verdict: partial.** `include/bsk_sensor.h:32-33`: two independent values, 1000 ms and 3,000,000 µs; the
comment `:29-31` says "three periods". But **the contract fixes both in absolute terms**: `7_Docs/PROTOCOL.md:84` ("The
board reads the sensor once per second", "when the last successful reading is more than 3 s old") and `:206` (`stale`:
"no successful reading for 3 s"). A formula `3 × period` would silently change a value of the contract if the
period changed.

- **Readers**: `sensor_board.c:85` (the period); `sht40.c:151` (the staleness).
- **Not derived**: the expectation of `t_judge` (`sim/test/mutations.txt:6938-6946`), written by hand.
- **Proposal**: keep two constants, both from the contract, and tie them with a compile-time assertion
  (`STALE_US == 3 × PERIOD_MS × 1000`): a change to one forces a decision on the other, with neither derived.
- **Action: submit to the human** (is the "three periods" relation intended, or only the value 3 s?).

## 5. Oversizing (O01 to O06)

### O01 — two copies of the session parameters

**Verdict: confirmed, measured.** `s.p = *p` (`components/session/session.c:630`) and `in.p = *p`
(`components/session/init.c:233`), never rewritten afterwards. The SESSION reads seven delays (`handshake_ms`, `home_ms`,
`still_ms`, `first05_ms`, `probe05_ms`, `retry_wait_ms`, `lost_ms`), the init four (`init_ms`, `name_ms`, `info_ms`,
`init_home_ms`); `keep` and `warm` are read only by `bsk_session_init` (`p->`).

- **Measured** (run 3234): `sizeof(bsk_session_params_t)` = 52 bytes on the target ABI; two copies, 104 bytes of
  `.bss`, in `s` (296 bytes) and `in` (128). The fields read are 44 bytes: 60 bytes at most to gain, out of 21,816 of
  `.bss` (232,624 bytes of DRAM free).
- **It is not a duplicated source of truth**: same origin, no write after the init.
- **Action: keep.** 60 bytes against two private sub-structures and their projection, a transformation that can
  be wrong. Keeping a pointer instead would change the contract: `include/bsk_session.h:57-59` does not ask the
  caller to keep its parameters alive, and `main/main.c:76` holds them on the stack of `app_main`.

### O02 — the LED keeps the whole snapshot

**Verdict: confirmed, measured.** `d.prev` (`components/led/led.c:71`), copied whole at each evaluation
(`led.c:223`, every 10 ms, `include/bsk_led.h:22`); `observe()` (`led.c:148-171`) reads only six pieces of information from it.
**Measured**: `bsk_status_t` is 132 bytes on the target ABI; `d` is 208 bytes, in `.data` (initialised,
`ceiling = 100`): it also costs 208 bytes of image. The six pieces of information fit in a dozen bytes.

- **Action: fix, through C27.**

### O03 — work repeated without change

**Verdict: confirmed; gain not concluded.** `last_op` rewritten at each observation in READY or FAULT
(`components/host/host.c:136-138`); `restore_note()` (`components/session/restore.c:73-90`) rebuilds the key, the FNV
checksum and rewrites the RTC memory at each READY step (`components/session/session.c:668`).

- **Not measured**: the time on the ESP32-C3 requires the board. An update on change would hold new states
  to invalidate (target, direction, key, position): one more cache.
- **Action: keep** as long as no measurement on the board shows a cost.

### O04 — the `memset` of the snapshot

**Verdict: confirmed, measured.** `components/session/session.c:700`; the 24 members of `bsk_status_t`
(`include/bsk_contract.h`) then receive a value, `:701-730`. **Measured**: 132 bytes zeroed per call.

- **What it still does**: it fixes the padding bytes, copied as they are by `d.prev = *st` (`led.c:223`), and
  gives 0 to a member added later without an assignment. No reader compares the representation (no `memcmp` on a
  `bsk_status_t` in `components/` or `sim/`).
- **Action: keep.**

### O05 — the functions with no embedded caller

**Verdict: confirmed, measured.** `bsk_session_next` (`components/session/session.c:685`), `bsk_txn_loop_on`
(`components/txn/txn.c:289`), `phy_raw` (`components/phy/phy_common.c:74`), `rx_deadline` (`:122`), `pres_deadline`
(`:151`) have callers only in `sim/`; `pend_t` (`components/phy/phy_common.h:127`) is read only by the simulated PHY.
**Measured**: the five functions are **absent from the final ELF** (run 3234; compiled into separate sections,
`-ffunction-sections`, the link removed them): they cost the board no byte.

- **Action: keep** (they serve the simulation and the tests; the image does not carry them).

### O06 — the reserved values

**Verdict: confirmed.** `CMD_HOME` and `CMD_RING_SET` never deposited (`include/bsk_contract.h:54`, `:66`, "kept so that the
members" keep their value; `components/session/cmd.c:290`); `MOTION_PLANNING` with no producer
(`include/bsk_contract.h:31`); `E_REJECTED` and `E_IDENTITY` "raised nowhere" (`include/bsk_err.h:64`, `:71`).
- **Measured**: an enumeration value costs nothing in memory; their names in the token tables a few bytes.
- **Action: keep** (stable numeric values of the contract); a reduction would be a change of contract, not a
  clean-up.

## 6. The findings of the closure pass (C06 to C13, C21, C26 to C28)

### C06 — TXN: the reply read after the acknowledgement

**Verdict: confirmed.** `components/session/session.c:526-528`: the cause read (`bsk_txn_error`), then `bsk_txn_ack()`
(IDLE), then `bsk_txn_reply()`; the header says the reply is readable "in DONE" (`include/bsk_txn.h:173`). It works because
`x.reply` is rewritten only at `components/txn/txn.c:332`. `cmd_custom_poll()` reads the reply before the acknowledgement
(`components/session/cmd.c:214`, `:227`).

- **What cannot be done**: move the acknowledgement after `on_reply()`: `init_reply()` deposits the next request
  (`components/session/init.c:96`) and the acknowledgement would put it back to IDLE.
- **Action: document** — `bsk_txn.h:173` says that the reply stays readable after the acknowledgement, until the next frame
  that replies, which is what the code does. Proof: the suite (no code changes).

### C07 — TXN: held slots and WAIT

**Verdict: confirmed** (a hardening, not a defect). `bsk_txn_held_end()` indexes `x.held[place]` with no bound beyond
`place >= x.n_held` (`components/txn/txn.c:212-217`); its only caller bounds `k < BSK_TXN_HELD_MAX`
(`components/session/motion.c:256`). `req_held` distinguishes WAIT held and WAIT sent (`txn.c:77`, `:331`, `:345`).

- **Action: document** the precondition `place < BSK_TXN_HELD_MAX` in `include/bsk_txn.h:92-96`. Nothing else:
  no faulty path.

### C08 — TXN: constructors wider than their uses

**Verdict: confirmed** (hardening). The `memcpy` of `emit` (`components/txn/txn.c:93`), of `bsk_txn_request` (`:159`),
of `hold` (`:131`) and of `bsk_txn_attach` (`:201`) come before `bench_core`; `bsk_txn_loop03/04` (`:189-197`) do not bound
`off`. All callers pass constant sizes and offsets; `drive.c` already checks it at compile time
(`components/session/drive.c:24`, `:48`), `ring.c` too (`components/session/ring.c:37`).

- **Action: document and compile-time assertions** at the other constant constructors (`init.c`, `session.c:127`
  for `AP_OFF + 3`), like `drive.c`. `bench_core` stays what it is: it judges an authorisation, not a buffer
  bound.

### C09 — dead state and derivable copies

**Mapping**: `x.now` = R01, `have07` = R02, `in.samyang` = R03, `rs_mark` = R04, the second maximum of `s.now` =
R07. Not re-verified here: see those entries.

### C10 — the aperture scale

**Mapping**: S01.

### C11 — the dimensions of the names and of the CUSTOM packet

**Mapping**: S02 (the name) and S03 (CUSTOM); R08 depends on them.

### C12 — the dimensions of the log

**Mapping**: S04 (`LEN04`, `LEN06`), S05 (the directions), S06 (`N_REF`), S10 (the line); the "single hexadecimal
rendering loop" is R09.

### C13 — the PWM scales and the 135

**Mapping**: S07 (LED), S08 (VD), S09 (`L(pct)`), S13 (`LT2_135`).

### C21 — the re-examination of the copies

**Verdict: confirmed**: the re-examination (`REEXAMEN_COPIES.md`) does remove the global "keep" and distributes the 33
families of `INVENTAIRE_COPIES.csv`. Checked against the code:

- K01 (`duty`): sole use, `components/led/led_board.c:45-46` — C26 below.
- K02, K03 (`prev`, `fam`): six pieces of information read, `fam` equal to `family(prev.session_state)` at the end of each
  evaluation — C27 below.
- K05 (Moonlite fallback): `components/host/host.c:43-46`, `:104-114`, `:790-794`; this fallback is in the contract
  (`7_Docs/PROTOCOL.md`), its removal is C29, outside V2.
- K15 (`rs_mark`): R04.
- K22, K23 (mirrors of the pair): C28 below.
- K26 (local snapshot): rebuilt on each call, `components/session/session.c:697-731`; no persistent copy
  on the SESSION side.
- K27 (sensor): `mine` private, `shared` published under a critical section, local copy of the reader
  (`components/sensor/sensor_board.c:77-86`, `:107-113`).
- K32 (parameters): O01.
- K33: R01, R02, R03.

**A count inconsistency on Codex's side**: `REEXAMEN_COPIES.md` announces "4 POLITIQUE"; the index of `RAPPORT.md`
carries 3 (C03, C05, C29) plus C04 "MIXTE", and the final note of `RAPPORT.md` says so ("POLITIQUE goes from 4 to 3"). The 29
findings count as 2 + 3 + 1 + 5 + 8 + 9 + 1. No effect on the firmware.

- **Action**: nothing to fix under C21; its families are dealt with in their entries.

### C26 — the LED's `duty` cache

**Verdict: confirmed; the effect on the board not concluded.** `duty` (`components/led/led_board.c:39`, Codex says `:38`) is
read only by the equality test `:45` and written at `:46` after two successful LEDC calls. **Measured**: 4 bytes of `.data`.

- **It is not a pure clean-up**: without it, `ledc_set_duty` and `ledc_update_duty` are called at each service, 100
  times per second (`BSK_LED_TICK_US`, `include/bsk_led.h:22`), instead of at each change. The effect on the PWM output and
  on the cadence of the SESSION task cannot be measured here: no host test runs `led_board.c`
  (`led_board.c:4`), and there is no board.
- **What it protects**: nothing functional; it avoids calls to the driver (introduced with the file, ticket #234, no
  incident).
- **Proof to require**: the build; on the board, the LED observed without flicker at constant intensity and the margin of
  the SESSION task (`DEBUG`, stack margins and `pair_late`) unchanged.
- **Action: submit to the human** — 4 bytes and a test against 100 calls per second to the driver, whose effect can only
  be proven on the board.

### C27 — the LED keeps only the past it reads

**Verdict: confirmed, measured.** `observe()` reads from the previous `session_state`, `CAP_LIMITS_REPORTED` (through `measured()`),
`focus_position`, `aperture_current`, `mark_sets`, `mark_clears` (`components/led/led.c:159-170`). `d.fam`
(`led.c:72`) is equal to `family(d.prev.session_state)` at the end of each `bsk_led_eval` (`led.c:151-154`, `:216-223`).
**Measured**: `d` = 208 bytes in `.data`, of which `prev` = 132.

- **To keep**: `t_fam`, `t_act`, `t_step`, `dir`, `punct`: starts of events, which cannot be recomputed from the present.
- **Mutants**: 18 blocks anchored in `observe`, whose `-` texts read `p->…` (`sim/test/mutations.txt`, blocks
  `led.c | observe`): to be re-anchored on the new memory. `d.fam` is read by the `-` text of `sim/test/mutations.txt:4408`
  and by five `+` texts of `intensity` (`:4284`, `:4456`, `:4461`, `:4466`, `:4471`): without `d.fam`, they no longer compile
  and are to be reworded, each with its rule.
- **Proof to require**: the standard proof (`test_led`; mutants re-anchored, same rules): first evaluation, family
  against step in F_INIT, arrival, mark gestures, loss of CAP_LIMITS_REPORTED.
- **Action: fix.**

### C28 — the mirrors of the periodic frames

**Verdict: partial.** The three relations exist: `s.ap` and four bytes of the 0x03
(`components/session/session.c:124-128`), `af_left` and the AF bit (`components/session/drive.c:31-35`), the role and the bit
of the 0x04 (`components/session/ring.c:70-77`). But:

- each pair has **a single writer**, a function that sets both together, on a single task; `drive.c:8-9` writes
  the invariant;
- the bytes of the frame are **never read back** as a state: `x.m03` and `x.m04` are read only by the transmission
  (`components/txn/txn.c:271`, `:279`). They are output registers, not a second authority.
- The construction "at frame preparation" that Codex proposes would make TRANSACTION ask for the SESSION's state,
  a dependency that goes upwards (`CLAUDE.md`, § Build, "none goes upwards"), or one more callback.

- **Action: submit to the human, recommendation: keep**, and bound the setters through C08.

## 7. Codex's "to keep" items: the sample verified

**Chosen**: those whose error would be the most costly (the PHY lock, the codec boundary, the RTC), those that
touch an R or S entry of this report (R07 and C16, S10 and C20, R04 and C22), and those whose argument is refuted in
a few lines (the double `have08`, `busy`, the store's key length). **Not sampled**: C18 (the helpers of
`phy_common.h`, run by `test_phy` and `fuzz_rx`), C23 (the memory ordering of the log, which reading alone does not prove and
which this report does not claim to prove), C25 (the build scripts, run by the CI on each run), and the other lines of
§ 6 of the audit.

| Kept item | Verdict and sources |
|---|---|
| C16 — `state` and `step` are not two copies | confirmed: `S_WATCH` serves READY and RESTORING (`components/session/session.c:71`, `:516`); `S_NONE` serves OFF and FAULT (`:213`, `:291`). Keep. |
| C17 — the second check of the lock | confirmed: `lock_open()` (`components/phy/phy.c:330`) before the call to the driver, then `lock_held()` (`:340`) or `lines_held()` (`:682`), which replays `cut()` if D2 fell during the call (`:610`, `:621`, `:707`, `:711`). Keep. |
| C19 — `fr_scan` and `fr_decode` | confirmed: `fr_scan` (`components/phy/phy_common.c:52-62`) judges the incomplete then calls `fr_decode` (`:61`), which revalidates (`:40-44`); `fr_decode` is also called on its own (`sim/test/test_phy.c`, `sim/fuzz/fuzz_rx.c`). Keep. |
| C20 — `vline` and the length of its lines | confirmed, with its precondition: `vline` passes to `put` the length that `vsnprintf` returns (`components/journal/journal.c:254-256`), safe because every format fits under `LINE_MAX`; that is what `fuzz.sh enum` checks under ASan (`sim/fuzz/fautes.txt:111-113`). Keep; S10 relies on it. |
| C22 — the RTC resumption reread under checksum and direction | confirmed: `components/session/restore.c:65` (FNV checksum, direction at most `BSK_APPROACH_DECREASING`) before any reuse. Keep. |
| C24 — `now_us > at_us` before the subtraction | confirmed: `components/sensor/sht40.c:151`; defended by the mutant `sim/test/mutations.txt:6943-6946` (`t_judge`). Keep. |
| § 6, aperture: `have08` twice | confirmed: `session_aperture()` (`components/session/cmd.c:82-89`) is also called by the ring (`components/session/ring.c:89`, `:130`) and on a 0x08 (`components/session/session.c:568`), without `aperture_cmd()` (`cmd.c:100`). Keep. |
| § 6, motion: `busy` | confirmed: `motion_restore()` starts a move without `busy` (`components/session/motion.c:215`); only a command sets it (`:210`): not derivable from the motion state. Keep. |
| § 6, store: the key length | confirmed: `components/store/store.c:134`, at the entry point, before the copy into a fixed buffer. Keep. |
| § 6, `bench_core` | confirmed: the last authorisation of the bytes sent (`components/bench_core/bench_core.c:91-100`); a prohibition of `CLAUDE.md`. Keep. |

## 8. Measurements (run 3234)

Build of `4_Firmware/build.sh` in `espressif/idf:v5.3.2`, `-Og`, `-ffunction-sections -fdata-sections`.

| Measurement | Value |
|---|---|
| Total image (`idf.py size`) | 291,256 bytes |
| DRAM used / total | 88,672 / 321,296 bytes (`.bss` 21,816, `.data` 7,456) |
| `sizeof(bsk_status_t)` | 132 |
| `sizeof(bsk_session_params_t)` | 52 |
| `sizeof(bsk_session_keep_t)` | 24 |
| `sizeof(bsk_frame_t)` | 252 |
| `s` of `session.c` / `in` of `init.c` | 296 / 128 bytes (`.bss`) |
| `d` of `led.c` | 208 bytes (`.data`) |
| `duty` of `led_board.c` | 4 bytes (`.data`) |
| `b` of `journal_task` (`host_usb.c`) | 600 bytes (`.bss`) |
| `x` of `txn.c` / `j` of `journal.c` | 1,896 (`.data`) / 9,536 (`.bss`) |
| `session_ack` / `ack` (`session.c`) | 18 / 98 bytes of code, two functions |
| `command` (`host.c`) | 78 bytes of code |
| `bsk_session_next`, `bsk_txn_loop_on`, `phy_raw`, `rx_deadline`, `pres_deadline` in the ELF | absent |
| `LEDC_TIMER_13_BIT`, `LEDC_TIMER_14_BIT` (ESP-IDF 5.3.2) | 13, 14 (`hal/include/hal/ledc_types.h:108`, `:120-121`) |

## 9. What is not concluded

- **The times** (O03, O04, C26): no measurement on the ESP32-C3 without a board. What is missing: a board and a cycle
  counter around `bsk_session_status`, `restore_note` and `put` of `led_board.c`.
- **The effect of C26 on the LED**: it can only be seen on the board.
- **The exact code gains** of R05, R06 and of the C27 fixes: they require the compiled diff; only the orders of
  magnitude of the data are measured here.
