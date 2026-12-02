# V1 — the reported defects and contracts, verified against the code

[Français](V1-defauts-contrats.fr.md)

**Date** : 2026-10-27
**Dernière révision** : 2026-10-27
**Statut** : active — verification V1 of the workshop's mitigation plan (`plans/mitigations-2026-10.md`, phase V); no
fix: the material for the phase M tickets and for the human's decisions
**Référencé par** : `4_Firmware/sim/fuzz/repro_v1.c`, `4_Firmware/sim/fuzz/repro_v1.sh`, `4_Firmware/sim/fuzz/README.md`

## 0. Base, method, what is authoritative

- **Base**: the head of `main`, `5fc392d`. The firmware there is the one Codex read:
  `git diff --stat f094fc2 HEAD -- 4_Firmware/components 4_Firmware/include 4_Firmware/main` is empty. Every
  `file:line` below was reread on this base; Codex's references hold, within one or two lines when it points at a comment
  instead of the line of code (said where it matters). Paths are relative to `4_Firmware/`, except
  `7_Docs/…`.
- **What is authoritative for a contract**: `7_Docs/PROTOCOL.md` and the code headers; the workshop spec (`spec.md`)
  for decisions. The other documents of `7_Docs/` are Codex's version on trial (#811) and are not cited.
- **What was executed**, in the pod (gcc 15.2.0, the suite's options and ASan, UBSan from `run.sh`):
  - `bash 4_Firmware/sim/fuzz/fuzz.sh build <out>`, then `replay-all`: 37 cases, 0 discrepancy, each verdict the
    one its name carries; then `replay` of each case cited;
  - `bash 4_Firmware/sim/fuzz/repro_v1.sh <out>`: the reproductions of C01 and C02 (§ 3), written for this report,
    run twice, outputs identical byte for byte;
  - both, likewise, on the runner, under the image of the `firmware` job (ubuntu:24.04, gcc 13.3.0): run 3236, a trial
    removed afterwards; the same verdicts, at the same instants (6107 bytes of output, twice), and 37 cases, 0 discrepancy.
- **Without hardware**, nothing is claimed about the real lens or the board: what the replays say is what the firmware
  does against the fake 135 (`sim/lens135.c`), the rogue lens (`sim/fuzz/rogue_lens.c`) and the simulated PHY. What can
  only be concluded with the board or the lens is marked "not concluded" in the entry, with what is missing.
- **The plan's "nature" classification** (§ 2.1) is a hypothesis: each FZ entry confirms or refutes it.

## 1. The table

| Id | Verdict | Effect today | Proposed action |
|---|---|---|---|
| FZ1 | **partial**: the defect is confirmed, its cause "reads `o64` without `have64`" is refuted | a short press read as long rewrites the mark (8 cases replayed) | fix, the continuity rule submitted to the human |
| FZ2 | confirmed | none (shown by the readers) | submit (header or code); opinion: the code, one line |
| FZ3 | partial (written for `CMD_HOME`, `CMD_RING_SET`, not outside the enumeration) | none (no host line); such a command would make it answer `ok` | submit the form to the human |
| FZ4 | partial (the precondition is written, in another place) | none on the lens; `refused` goes up | submit, with FZ3 |
| FZ5 | confirmed | none (no host line); if reached, the 135's flash written with an unnamed value | submit, with FZ3; opinion: refuse before the narrowing |
| C01 | **confirmed by execution** | a `CUSTOM` ended by another's reply; a flash written behind `er link bus` | fix (external contract: `PROTOCOL.md` § 3.1) |
| C02 | **confirmed by execution** | `js` with no reply; the USB line deaf until restart (read) | fix |
| C03 | confirmed (policy) | a `0x1D` sent towards a target outside the current limits | submit to the human |
| C04 | partial: the button, a branch of FZ1; the ring role, a written policy | — | button with FZ1; the rest submitted |
| C05 | confirmed (policy) | stillness judged over a window that spans a gap in `0x06` | submit to the human |
| C14 | partial: three points out of four overlap FZ3 to FZ5; `ok && err` never produced | none | with FZ3 to FZ5; `STORE` kept |
| C15 | confirmed (a description, not a defect) | none | keep, document |
| C29 | confirmed (documented policy, [D26]) | `:GP#` returns a position with no age | submit to the human (external contract) |
| D1 | confirmed | — | fix the text |
| D2 | partial | — | fix the text |
| D3 | confirmed | — | fix the text |
| D4 | confirmed | none (`cu.wait` false outside READY) | fix the text |
| D5 | confirmed | — | fix the text |
| D6 | confirmed | — | fix the text |
| D7 | confirmed | — | fix the text |
| D8 | confirmed | — | fix the text |
| D9 | confirmed | — | fix the text, keep the guard |

## 2. The fuzzing: FZ1 to FZ5

### FZ1 — a short press released during lost or short `0x05` is read as long

**Verdict: partial.** The defect with an effect is confirmed; the mechanism in the title ("`mark_button` reads `o64`
without `have64`") is the cause of none of the stored cases.

**The replay.** The 33 P8 cases of `sim/fuzz/cases/` (`session/` 20, `host/` 11, `command/` 2), replayed one by one
(`fuzz.sh replay`), give their verdict. The 8 `pass-P8-press-*` cases are the defect with an effect: a real press of 0.20 to
0.81 s, read as 1.02 to 3.13 s, rewrites the mark at the current position instead of going to it (PROTOCOL.md § 2, line
`j`: "decided on release: < 1 s = `jg`, 1 to 4 s = `js`"). The 25 `pass-P8-have64-*` cases are writes that follow a real press
of 1 to 4 s (the `press` oracle, judged first, does not bite): the `have64` oracle flags an interrupted observation there,
not a wrong effect.

**Why the cause in the title is refuted.** In the 33 replays, the `0x05` that carries the release is 97 bytes long (the
line `button read released (0x05 of 97 bytes)`). `lens_rx_frame` sets `have64` and `o64` on any `0x05` longer than 65
bytes (`components/session/lens_rx.c:67-70`), before `cmd_button` reads the button in the same frame
(`components/session/session.c:566`, then `:577`). At each decision, `have64` is therefore true and `o64` fresh: a
`have64` guard in `mark_button` changes none of the 33 verdicts.

**The cause.** `mark_button` (`components/session/mark.c:250-264`) measures the time between two observations of bit 3 of
offset 64, and nothing tells it that the observation was continuous between the two. Three branches, counted on the
stored cases (the rogue lens's rule and the duration of the gap, read in each replay):

| Branch | What the board sees | `press` | `have64` |
|---|---|---|---|
| (i) lost `0x05`, less than `lost_ms` (2 s) | no staleness; `mark_button` is not called during the gap; the release dated at the resumption | 5 (`g3036-55` 1.23 s, `g831-102` 1.00 s, `g833-334` 0.77 s, `g834-143` 0.94 s, `g107-68` 1.89 s) | 0 |
| (ii) `0x05` read without offset 64 (29 to 65 bytes) | read (`lens_rx.c:56-70`), they re-arm the loss (`session.c:569-570`); `have64` stays true, it means "received in the session" (`lens_rx.h:24-25`), and `o64` keeps the press | 2 (`g103-16`, `g108-543`) | 18 |
| (iii) lost `0x05`, `lost_ms` or more | staleness clears `have64` (`session.c:451-453`, `lens_rx.c:118`) but keeps `o64`, `k.pressed` and `k.t_press` (`mark.c:41-43`); the resumption is a complete `0x05` | 1 (`g110-206`, 3.09 s) | 7 |

**The contract today.** `components/session/lens_rx.h:76-77`: "o64 is only read behind have64" — false,
`mark.c:253` reads it without it; but the discrepancy has no effect in the stored cases (above). `lens_rx.h:26-27`: `o64` is
"that of the last 0x05 that carries it", a last observation, not the current state of the button. `mark.c:248-249`:
"Everything is decided on release". PROTOCOL.md § 2, line `j`: the thresholds of 1 s and 4 s, with nothing on continuity.

**The assumed nature** ("real defect, effect on the user"): confirmed for the effect; the mechanism is to be corrected
in the plan (§ 2.1 and the backlog, "mark_button reads o64 without have64").

**Not concluded without hardware.** The real captures cited by Codex (842 `0x05` from the 135, all 97 bytes long) show
no occurrence of branch (ii). Branches (i) and (iii) require `0x05` lost in a row while the
`0x06` gets through (0.77 s at least in the stored cases): their frequency on the board is not known.

**The proof to require.** The 8 `pass-P8-press-*` cases replayed `VERDICT pass`; the 25 `pass-P8-have64-*` cases replayed according
to the rule decided (pass, or the `have64` oracle rewritten for the rule, in the same ticket); and in the suite, a scenario
written by hand for each branch (i), (ii), (iii): a 0.2 s press released in the gap writes nothing to NVS
(`g_store_sim.writes` unchanged), and what the board does instead, according to the rule.

**Proposed action: fix** (decided by the human on 2026-10-25), **the rule submitted to the human**: what breaks the
continuity of a press. A `have64` guard fixes nothing. A rule is needed that covers the three branches: for example,
any interval between two `0x05` that carry offset 64 longer than a threshold, or any `0x05` read without it, makes the
press in progress be forgotten. The threshold, and what becomes of the forgotten press, are to be decided.

### FZ2 — `lens_rx_frame` clears `ack1d`/`ack1c` before knowing whether the frame is read

**Verdict: confirmed.** `components/session/lens_rx.c:54` resets `ack1d` and `ack1c` to false for any frame, then
`:56` returns 0 without reading anything for a `0x05` or a `0x06` before the loop or too short. Replayed
(`cases/lens_rx/pass-P4-before_loop-g6-69.bin`): `op 2` a 129-byte `0x06` that carries a 1D acknowledgement, `op 3` a one-byte
`0x06`, not read, returned 0: `ack1d 1 -> 0`.

**The contract today.** `lens_rx.h:67-70`: a `0x05` or a `0x06` that is not read "is not received: it does not re-arm
the loss and replays nothing of what the SESSION reads from it"; `lens_rx.h:42-43`: `ack1d`, "the last frame
received carried a 1D acknowledgement". **The discrepancy**: a frame "not received" changes two published fields. For a frame
of another type (a `0x40`, a `0x0A`), the clearing conforms to the header: it is received and carries no acknowledgement.

**No effect, shown by the readers.** The only two readers are `components/session/motion.c:268` (`stopped`) and
`:275` (`mv_frame`), both in `motion_frame`, which returns at once for a type other than `0x05` or `0x06`
(`motion.c:274`); now a frame not read returns 0 (`lens_rx.c:56`), passed as is to `motion_frame` (`session.c:576`). And
every `0x05` or `0x06` read clears then rewrites both fields before any reader (`lens_rx.c:54`, `:88-91`).

**The assumed nature** ("discrepancy between the contract and the code, no observed effect"): confirmed.

**The proof to require.** The board's behaviour is unchanged under both options: the suite green, and faults
6 to 10 of `sim/fuzz/faults.txt` (`fuzz.sh bite <out> fuzz_lens_rx`) still bite. Then, depending on the option:
- the code (the clearing moved after line 56): `cases/lens_rx/pass-P4-before_loop-g6-69.bin` replayed `VERDICT pass`,
  the `lens_rx` entry removed from `CONNUS` in `sim/fuzz/fuzz.c:103` (otherwise libFuzzer would count a failure that no
  longer exists);
- the header (the exception written): the `before_loop` oracle of `sim/fuzz/fuzz_lens_rx.c:153` rewritten for the new
  contract, in the same ticket, and the case replayed `pass`.

**Proposed action: submit to the human** (plan § 6.2). Opinion: the code. It is one line moved, the header stays true
with no exception, and the bench's oracle does not have to change.

### FZ3 — a command outside the enumeration receives no acknowledgement

**Verdict: partial.** The fact is confirmed. The contract is written for some of the cases, not for the others.

- **The code.** `components/session/cmd.c:290-291`: `default: break;`, with no acknowledgement, for `CMD_HOME`, `CMD_RING_SET` and
  any value outside the enumeration. But `cmd.c:252-254` returns `E_BUSY` to the same command when a move or a
  `CUSTOM` is in flight: the outcome depends on the state. Replayed (`cases/command/pass-ACK-first-g3001-7.bin`): the fake 135, the
  session in OFF, op 255, no acknowledgement.
- **The contract today.** `include/bsk_session.h:83-84`: the command "returns its acknowledgements […]: ACK_REJECTED alone […],
  or ACK_ACCEPTED then […]"; `:103`: "CMD_HOME and CMD_RING_SET are never deposited (no HOST line): no
  acknowledgement". Nothing about a value outside the enumeration. The caller, `components/host/host.c:177-178`: "The session
  deposits one for each command that HOST deposits, within the call […]: it is always read".
- **The discrepancy.** With no acknowledgement, `deposit` (`host.c:181-191`) leaves `first` at zero, that is `{seq 0, ACK_ACCEPTED, E_OK}`
  (`include/bsk_contract.h:114`, `ACK_ACCEPTED` is 0), and `command` answers `ok` (`host.c:210-211`) to a command that
  nobody served. **No host line leads there**: the deposits of `host.c` (`:348`, `:404`, `:409`, `:423`,
  `:427`, `:441`, `:462`, `:464`, `:628`, `:734`, `:821`, `:825`) carry only served ops.

**The assumed nature** ("unwritten internal contract"): half. The contract is written for `CMD_HOME` and `CMD_RING_SET`,
not for values outside the enumeration; and the dependency on the state is written nowhere.

**The proof to require**, according to the form decided:
- contract only (`bsk_session.h`): a text correction (the mechanical proof that only comments change,
  the method of #806), and `fuzz_command` no longer drawing ops outside the contract, or its `ACK first` oracle
  exempting them, in the same ticket;
- loud assertion: `cases/command/pass-ACK-first-g3001-7.bin` replayed, its outcome becomes the intended stop (P1), said in
  the bench report; the suite green.

**Proposed action: submit to the human** (plan § 6.3; a silent guard is ruled out, R1). What keeping it as is
costs: HOST's lying `ok` reply the day a line deposits such an op.

### FZ4 — the `arg` of `CMD_LENS_CUSTOM` is not checked; `bench_core` refuses and counts

**Verdict: partial.** The fact is confirmed; the contract is written, in two places that complement each other without citing each other.

- **The code.** `cmd.c:189-191` sets `0x38` and `(uint8_t)(0x30 + c->arg)` for any `arg >= 0`, without a check;
  `components/bench_core/bench_core.c:58-63` refuses the byte whose `v = d - 0x30` has a nibble above 2. Replayed
  (`cases/command/pass-P5-refusal-g3001-11.bin`): `arg` 1494328333, `'P' 0x38 0x3D` refused, nothing sent,
  `bsk_bench_refused()` at 1, the command refused `E_FORBIDDEN`.
- **The contract today.** `include/bsk_contract.h:68-73`, the precondition: "arg < 0: read it; otherwise write it,
  arg = high << 4 | low, […] each position 0, 1 or 2"; `cmd.c:171-172`: "The value is not checked here:
  bench_core checks the byte sent and refuses what the 135 would not write"; PROTOCOL.md § 3.1: "`er refused` (refused
  by `bench_core`: never for a well-formed command)".
- **The discrepancy.** With an `arg` outside the precondition, `refused` of `DEBUG` and the `* refused` line say that a
  forbidden frame was attempted, which is accurate. No host line leads there: `host.c:720-724` deposits only -1, or
  `h << 4 | b` with `h` and `b` from 0 to 2.

**The assumed nature** ("unwritten internal contract"): partly refuted. The precondition is written in
`bsk_contract.h`, and `cmd.c` says it is not checked; what is missing is the link between the two.

**The proof to require** and **the proposed action**: those of FZ3, in the same decision; `cases/command/pass-P5-refusal-g3001-11.bin`
according to the form decided.

### FZ5 — the same `arg`, truncated, falls back into the list; `0x30 + arg` in `int`

**Verdict: confirmed**, both points.

- **The truncation, replayed** (`cases/command/pass-P5-write-g3004-38.bin`): `arg` 20000, the byte `(uint8_t)(0x30 + 20000)` =
  `0x50`, that is `v = 0x20`: `bench_core` admits it (`bench_core.c:63`) and `'P' 0x38 0x50` is sent, configuration WRITE 20.
  `bench_core` judges the byte sent, as its header says (`bench_core.c:47-50`): it cannot know that the `arg`
  named another.
- **The overflow, read** (`cmd.c:191`): `0x30 + c->arg` is an addition in `int`; for `arg > INT32_MAX - 0x30`, it
  overflows, undefined behaviour. UBSan does not see it under gcc (RAPPORT.txt § F3.6: a case written by hand,
  `arg` INT32_MAX, gives P5 refusal with no UBSan error): it is a reading, not an execution result.
- **The contract today**: that of FZ4. **The discrepancy**: an `arg` outside the precondition can designate, after
  narrowing, another admitted configuration.

**The assumed nature** ("unwritten internal contract; no host line leads there"): confirmed for the path
(`host.c:720-724`). But it is the board's only path to a lens's flash, the exception of `CLAUDE.md`
(§ Interdits): by the irreversibility criterion, a write that the command does not name weighs more than FZ3's lying
reply.

**The proof to require.** `cases/command/pass-P5-write-g3004-38.bin` replayed `VERDICT pass` (no `'P' 0x38` with a byte
other than the `arg`'s), and, in the suite, `CMD_LENS_CUSTOM` with `arg` 20000 and INT32_MAX: nothing sent
(`--wrap=bsk_phy_send`, like `test_session135`).

**Proposed action: submit to the human**, with FZ3. Opinion: check the `arg` in `cmd.c` before the narrowing, or
a loud assertion: not just the written contract.

## 3. Codex's closure pass: C01 to C05, C14, C15, C29

### C01 — CUSTOM: an `E_BUS` after the write does not lock `cu.desync`

**Verdict: confirmed by execution.**

**The reproduction.** `bash 4_Firmware/sim/fuzz/repro_v1.sh <out> c01-now` (and `c01-held`, `c01-control`,
`c01-write`). The property is written by hand at the top of `sim/fuzz/repro_v1.c`: a `CUSTOM` is never ended by
the reply to an earlier `CUSTOM`. The fake 135 gives one reply per `0x40` request, in order, and the bench counts
both. The E_BUS after the write is the wrapper of `bsk_phy_send`: the frame goes to the simulated PHY (the lens receives it),
then E_BUS is returned. A's reply is delayed by 40 ms by the rogue lens.

```
c01-now : A = CUSTOM READ, sent immediately, E_BUS returned after the write
t=5011856 request 0x40 no. 1 sent: 40 50 FA 00 — then E_BUS_WRITTEN returned (uart_wait_tx_done failing after the write)
t=5011856 'CUSTOM READ' -> 'er link bus' (0 µs after the line)
t=5074856 request 0x40 no. 2 sent: 40 50 FA 00              (B, accepted: nothing is locked)
t=5114777 reply 0x40 no. 1 received: 40 50 FA
t=5114777 'CUSTOM READ' -> 'ok 00 00 00 00 00 00 00 10 …' (39921 µs after the line)
t=5130599 reply 0x40 no. 2 received: 40 50 FA                 (its own, without a requester)
VERDICT c01-now DEFECT: B, request no. 2 received by the lens, ended ACK_COMPLETED on receipt of reply no. 1 (that of A) at t=5114777, 39921 µs after its send (the fake 135 replies 50 ms at the earliest); reply no. 2, its own, arrives at t=5130599 with no requester
c01-held   : A requested between the 0x03 and the 0x04, held, sent behind the 0x04, E_BUS: 'er link bus' (FAILED),
               then the same: VERDICT c01-held DEFECT
c01-control   : A without E_BUS: B ended by reply no. 2, its own: CONTROL c01-control HOLDS
c01-write : CUSTOM WRITE 21, E_BUS after the write: 'er link bus', and the fake 135 stored 0x21 in its flash
```

**The code.** `cu.desync` is set only on `E_TIMEOUT` (`components/session/cmd.c:219`) and on forgetting a `CUSTOM`
still `WAIT` (`cmd.c:239`). The immediate path refuses A (`cmd.c:193-196`, commented "E_FORBIDDEN, E_BUS: nothing
sent"); the held path ends it FAILED (`components/txn/txn.c:142`, `request_out` `:103-115`, then
`cmd.c:218-220`). On the board, `bsk_phy_send` returns E_BUS in two cases: the previous frame not finished, and nothing is written
(`components/phy/phy.c:541-544`); or the bytes written by `uart_write_bytes`, then `uart_wait_tx_done` failing
(`phy.c:550-557`). In the second case, the frame may have left.

**The contract today.** PROTOCOL.md § 6: a request "ends with its reply, with its deadline, or with its
failed transmission"; § 3.1: "`er link bus` (the failed transmission)", and the refusal `er link desync` only after
`er link timeout` or an `er link aborted` from loss; `include/bsk_txn.h:43-44`: "Only its failed transmission ends it
earlier (E_BUS, E_FORBIDDEN)"; `include/bsk_session.h:100-102`: the refusal `E_DESYNC` only "after a deadline".
**The discrepancy, internal to the code**: `txn.c:264-266` and `bsk_txn.h:127-128` already treat a `0x04` failed with E_BUS as
"perhaps sent"; a request failed in the same way is treated as not sent.

**Not concluded without hardware.** (1) The frequency of a failing `uart_wait_tx_done` after the write: a wait of
100 ms for a frame of a few milliseconds; `tx_timeout` of `DEBUG` counts it, and no record of it is in the
repository. (2) The real 135: the fake has only one reply buffer (`sim/lens135.c:780-865`, `h40` and `reply40_task`), and
two requests less than 50 ms apart give only one reply there; what the real one does is not established. The real delay of a reply has no established bound (PROTOCOL.md § 6).

**The proof to require.** `repro_v1.sh <out> c01-now` and `c01-held` give `HOLDS` (B refused `er link desync`,
or ended by its own reply), `c01-control` stays `HOLDS`. In the suite, a scenario written by hand: the E_BUS after
the write, then a second `CUSTOM READ`, refused or served by its own reply. And Codex's checks: the failure before
the write, after it, held then failed, A's late reply during B, the refusal by `bench_core` and `E_ABORTED` before
transmission. **The simulated PHY does not distinguish** the two E_BUS (`sim/phy_sim.c:316-319` sends nothing): if the fix
distinguishes them, the ticket gives the bench the "written" E_BUS (the wrapper of `repro_v1.c` is its model).

**Proposed action: fix.** It is a change of external contract: `PROTOCOL.md` § 3.1 changes in the same commit
(`er link desync` also after `er link bus`, or whatever replaces it). The choice between the lock on any E_BUS (Codex's
minimal closure: a `0x40` refused before the write also locks) and the NOT_SENT / MAY_HAVE_SENT distinction in
the PHY's result belongs to the human. The `c01-write` finding (a flash written behind a reply that says
"failed transmission") goes to the same ticket: the text of `er link bus` is false in that case.

### C02 — the mark: a consumed result and a requester still alive, replaced

**Verdict: confirmed by execution.**

**The reproduction.** `bash 4_Firmware/sim/fuzz/repro_v1.sh <out> c02-focal` (and `c02-loss`, `c02-control`). The
property, at the top of `repro_v1.c`: `js` answers at most 2 s after its line, plus 100 ms. The store holds its operations
(`store_sim`, `hold`) like its task on the board; the result of the `js` write is returned just before the `0x05` of the
release.

```
c02-focal : the barrel button pressed at 5.0 s; 'js' at 5.5 s: BSK_HOST_LATER; the barrel button released at 6.5 s
t=6503244 this 0x05 (97 bytes, button released) carries focal length 1550 instead of 1350 (tenths of mm)
t=6503244 the store returns its held operations, just before this 0x05 (97 bytes, button released)
summary: 2 writes (PUT, DEL) deposited to the store; the final ack of `js` (seq 1): none; `js` still without reply
VERDICT c02-focal DEFECT: `js` (t=5500000) without reply 30 s after its line (PROTOCOL.md § 2: 2 s at most); no other line is served during that time (bsk_host.h)
c02-loss  : the 0x05 stream lost for 2.2 s, the 0x06 alive; 'js' during the loss; the release at the first 0x05 resumed:
             VERDICT c02-loss DEFECT (the same)
c02-control : 'js' without button: 'ok': CONTROL c02-control HOLDS
```

**The path, in the code.** In `on_frame` (`components/session/session.c:564-578`): `mark_frame` sees the key change
(`components/session/mark.c:191-195`) and calls `mark_poll`, which collects the result of `js`: `w.wait` false, `w.done` true
(`mark.c:141-143`). Then `cmd_button` (`session.c:577`) handles the long release: `mark_set` looks only at `w.wait`
(`mark.c:211`), `write` clears `w.done` (`mark.c:154`), and `mark_fly` replaces `mk.seq` and `mk.board` (`cmd.c:110-117`).
The final acknowledgement of `js` is never deposited. The end-of-step `cmd_mark_poll` (`session.c:680`) comes too late.
- The window is wider than Codex's scenario: any `mark_poll` called by `mark_frame` collects the result (a
  reply to the `0x08` received in READY also changes the key: `lens_rx.c:92-93`, `mark.c:190`), and a long release handled
  **in the same step**, before the end of the step, takes its place. Only the long press can do it: a host line is served
  only after the step, when `cmd_mark_poll` has drained the result.
- On the 135, whose focal length does not change, the key changes through the staleness of the `0x05` (`session.c:451-453`: the key
  becomes "") and through its resumption (`c02-loss`).

**The effect on the board** (read, not executed: `host_usb.c` is not compiled on the host). `bsk_host_later` returns
`BSK_HOST_LATER` without end (`host.c:865`). The USB task waits for the reply with no limit (`components/host/host_usb.c:110`,
`portMAX_DELAY`) and `bsk_host_usb_service` takes no other line (`host_usb.c:211-222`). The watchdog does not
monitor it (`host_usb.c:40-44`), and that choice rests precisely on the bound of the wait. **The USB line stays deaf
until the board restarts**; the SESSION continues.

**The contract today.** PROTOCOL.md § 2, line `j`: "`js` and `jx` answer when the NVS write is finished,
2 s at most after the line", and "`er busy` during the write of another gesture (`js`, `jx`, the long press)";
`include/bsk_host.h:55-57`: "The wait is bounded: the session always finishes the command";
`include/bsk_session.h:89-94`; `cmd.c:43-46`: "Only one: mark.c refuses a gesture as long as the write of the previous one
is waiting for its result"; `mark.c:53-55`: "One gesture at a time: each write result is therefore its own". **The discrepancy**:
"waiting for its result" is judged on `w.wait`, which `mark_poll` turns off before the requester (`mk`) has received the result.

**The proof to require.** `repro_v1.sh <out> c02-focal` and `c02-loss` give `HOLDS`, `c02-control` stays `HOLDS`. In
the suite, the scenario written by hand (the store held, the key changed and the long release in the same step): `js`
answers `ok`, and the long press is refused `er busy` (its `* btn` line). Then Codex's checks: the deadline does not
cancel the STORE; a late success updates the right key and the counters with no second acknowledgement; no available
result is overwritten; the next press becomes possible again after draining; the keys A→B→A, the immediate result, the
exit from READY. **The trap Codex names**: adding only `w.done` to the guard of `mark_set` would block the
subsequent writes after a deadline (`cmd_mark_poll` no longer drains when `mk.wait` is false, `cmd.c:123`).

**Proposed action: fix** (M1, with FZ1).

### C03 — an admitted target does not carry the validity of its limits

**Verdict: confirmed** (a policy, not a violation of the written contract).

- **What the code does.** `motion_admit` judges the target against the limits of the last `0x06`, once, at deposit
  (`components/session/motion.c:195-199`, `:205`); `mv_start` keeps it in `m.target` (`motion.c:132`). Neither the start
  deferred behind the monitoring of a stop (`stop_end` -> `mv_send(m.target)`, `motion.c:115-119`, `:103-112`), nor the
  resends of the `0x1D` (`motion.c:313-317`) judge it again. The return to the mark, on the other hand, gives up if the limits or the key
  change (`components/session/restore.c:152-162`).
- **What the texts say.** PROTOCOL.md § 2, line `f<n>`: `er range limits` "refused before transmission"; requested
  during a stop, "accepted […] but its `0x1D` leaves only at the end of that stop […] 4.5 s at most after the first";
  § 7: the limits "apply to any goto". The code commits beyond that, in a comment: `motion.c:145-146`,
  "a target that the lens would clamp is not sent (limits of the 0x06 tightened)"; and the margin of 5 steps, a
  decision of the human, exists to "never reach the end stop" (`lens_rx.c:21-23`). The spec: [D66], `ARRIVED` is
  stillness, with no tolerance on the position.
- **The scenario** (Codex, reread): limits [100, 1000]; `f900` accepted during the monitoring of a `q`; a `0x06`
  publishes [100, 800]; the stop confirmed, `stop_end` sends the `0x1D` towards 900. The lens clamps the target; the board concludes
  `ARRIVED` on stillness (`motion.c:161-162`), and `g` returns `ok` off target.
- **Not concluded without hardware**: that a lens changes its published limits during a session. A limiter of the 135 is
  known (`7_Docs/E-Mount/samyang.md` § 4.3), but its effect on offsets 7-10 of the `0x06` is not established; the fake
  135 does not model it (`sim/lens135.c`, S7).

**The proof to require** (if the policy changes). A scenario written by hand in the suite: the limits of the `0x06`
tightened while waiting for the start, then between two resends; the target that has become out of limits is not sent, and
the goto's outcome follows the rule decided. The fake 135 does not change its limits: the rogue lens does (`ROGUE_FIELD` on
offsets 8-11 of the `0x06` message).

**Proposed action: submit to the human.** Codex's recommendation: refuse or abandon a target that has become
inadmissible before it is sent, and decide separately the fate of a move already under way. What the status quo costs: the
comment of `motion.c:145-146` is false in that case, and the end-stop margin is no longer guaranteed. If the policy
"admission only" is kept, that comment is to be corrected.

### C04 — staleness of the `0x05`: the button and the ring role survive

**Verdict: partial.**

- **The button: confirmed, it is branch (iii) of FZ1.** `lens_rx_stale(0x05)` clears `have64` and keeps `o64`
  (`lens_rx.c:117-121`); `mark_forget` is not called on staleness, and `k.pressed`, `k.t_press` survive
  (`mark.c:41-43`); `mark_button` reads `o64` without `have64` (`mark.c:253`).
- **Same root as FZ1?** Yes for the root: a press duration measured across an interrupted observation. But
  staleness is only one of the three forms of that interruption, and it covers only 1 `press` case out of 8
  (`g110-206`) and 7 `have64` cases out of 25. Codex's remedy (forget the press on staleness) leaves branches (i)
  (gaps under 2 s, 5 `press` cases) and (ii) (short `0x05`, sticky `have64`, 2 `press` cases). **FZ1 is not fixed
  by C04 alone**: FZ1's rule must cover the three branches.
- **"Regular short `0x05` keep `t05` fresh without updating `o62`/`o64`"**: confirmed
  (`lens_rx.c:56-70`, `session.c:569-570`). The same effect affects `oss` of `t` (`session.c:730`, guarded by `have64`, which
  short `0x05` do not clear) and `mf` (`session.c:729`, `o62` reset to 0 only on staleness, `lens_rx.c:120`).
- **The ring role: a written policy.** `ring_frame` changes the role only if `have62` (`ring.c:187`); it
  survives staleness. PROTOCOL.md § 7: "The ring role (`ring`) and the aperture it publishes remain the
  last ones". The code keeps the contract; it is the policy itself that Codex questions.
- **`have66` kept on staleness**: confirmed (`lens_rx.c:118` does not clear it). A single reader, the ring's
  log (`ring.c:186`), which reports only a change: `lens_rx.h:77-78` says so and justifies it.

**The proof to require.** For the button: that of FZ1. For the ring role, if the policy changes: a scenario
written by hand, a short `0x05` after staleness, with the role known then unknown; and PROTOCOL.md § 7 in the same
commit.

**Proposed action.** The button: fix, with FZ1 (M1). The ring role, `oss` and `mf` after short `0x05`:
submit to the human, with this fact: in the captures, no short `0x05` was seen.

### C05 — stillness: a gap in `0x06` does not reset the window

**Verdict: confirmed** (a policy).

- **What the code does.** `still` returns false without `have06`, without touching the tracking (`components/session/still.c:18`); the
  window (`w->t`, `w->rx06`) is reset only on a change of position or on a non-zero motion byte
  (`still.c:19-23`). It is true beyond 300 ms **and** ten `0x06` since its start (`still.c:24`). A gap
  in `0x06` of less than 2 s does not even clear `have06`: `still` continues on the last position, and the count of
  `0x06` waits for their return. The absence of `0x05` gives `move` = 0 (`lens_rx.c:119`, `:60` for a `0x05` shorter than
  62 bytes), indistinguishable from a zero motion byte.
- **Its three uses**: the start-up homing (`session.c:363`, `:439`), arrival (`motion.c:155`, `:161`),
  the monitored stop (`motion.c:268`).
- **What the texts say.** The spec, [D66]: "stillness observed […] by the v1 criterion: same position in the
  0x06, motion byte of the 0x05 zero, 300 ms and ten 0x06"; `still.h:5-7`: "for more than 300 ms and over at least
  ten 0x06". Neither says whether the 300 ms must be observed without interruption. PROTOCOL.md does not give
  the criterion.
- **The scenario** (Codex, reread): a window opened before a gap in `0x06`; on return, at the same position, it takes only
  the `0x06` missing from the count of ten since the start of the window (Codex counts ten, at worst), whereas less
  than 300 ms have elapsed since the resumption: the duration is counted from the start of the window, before the gap.

**The proof to require** (if the policy changes). A scenario written by hand for each use (homing, arrival, stop): a
gap in `0x06` inside the window, then `0x06` at the same position for less than 300 ms, and no
stillness. The windows stay separate, and silence alone never counts as a stop.

**Proposed action: submit to the human**: must the proof of stillness be continuous? If so, the reset
happens at the gap, including when `still` is not called during it (Codex).

### C14 — public commands and results that allow meaningless combinations

**Verdict: partial.**

- `op` and `arg` carry the target, the delta, the sentinel `BSK_MARK_HERE` (`include/bsk_contract.h:76-82`) and the `arg` of
  CUSTOM (`:68-73`) in a single `int32_t` (`:106-110`): confirmed, and with no effect. Each op has a single producer in
  HOST or the button (`cmd.c:301`).
- The reserved ops with no acknowledgement: that is **FZ3**. The truncated CUSTOM `arg`: **FZ4** and **FZ5**.
- `ok && err` of STORE: **never produced**. `get` sets `ok = e == ESP_OK` and `err = e != ESP_OK && e != NOT_FOUND`
  (`components/store/store.c:63-64`); PUT and DEL do not set `err`, reset to zero (`store.c:105`, `:109-110`). The
  only reader, `on_result` (`mark.c:136-137`), would not be misled by it.
- Codex itself concludes that no hostile `arg` gets around HOST: confirmed (FZ3 to FZ5).

**The proof to require** and **the proposed action**: those of FZ3 to FZ5, in the same decision. STORE: keep. The
producer is single, and the impossible combination costs nothing; to be revisited only if the fix of C02 introduces
an explicit state of the operation, as Codex suggests.

### C15 — the status: a projection, not a second authority

**Verdict: confirmed, as a description.** No defect.

- `bsk_session_status` rebuilds the snapshot on each call from its authorities (`session.c:697-731`): `moving` from
  MOTION, the limits from LENS_RX, `mark_valid` from MARK. No reader feeds it back.
- `CAP_LIMITS_REPORTED` means "a `0x06` read", not "admissible limits": `session.c:715`, said at
  `:694-696`; the known limits are `limits_valid` (`:707`).
- `position_valid` adds READY (`session.c:705`); the LED measures outside READY on `CAP_LIMITS_REPORTED`
  (`components/led/led.c:130`, `measured`): two different predicates, which are not interchangeable.
- `CAP_APERTURE` and `CAP_APERTURE_READBACK` are always set together (`session.c:714`); HOST reads only the first
  (`host.c:295`).

**What the status quo costs**: nothing in the code; a false comment, below. **What it protects**: a single
producer, and readers that recompute nothing. **The proof to require** for the documentation: the mechanical proof
that only comments change.
**Proposed action: keep, document.** Say in `bsk_contract.h` what `CAP_LIMITS_REPORTED` means (a
`0x06` read, not admissible limits). Its current comment, "the end stops are announced, otherwise measured at
homing" (`include/bsk_contract.h:46`), contradicts `session.c:694-696` ("never measured"). Renaming `measured` in
`led.c` remains optional (Codex: "if necessary"). C04's finding on `oss` (sticky `have64`) is not C15's:
it goes with FZ1 and C04.

### C29 — Moonlite: `:GP#` and `:GN#` return a historical position with no age

**Verdict: confirmed** (a documented policy).

- **What the code does.** `keep_position` keeps the last position published with `position_valid`, forgotten in OFF or
  when the identity changes (`host.c:100-115`); `moon_position` returns it when the position is no longer valid
  (`host.c:788-793`); `:GP#`, and `:GN#` without `:SN` (`host.c:801-802`).
- **What the texts say.** PROTOCOL.md § 4: "`:GP#` returns the position when it is valid […]; otherwise, outside
  `READY` as in `READY` without it, the last valid position read, forgotten when the lens is removed
  (`boot_state=off`) or when another lens identifies itself, `0000#` without it". The spec, § 4.5.4, [D26] ("Outside `READY`,
  `:GP#` answers like the v1") and its [Audit] (in `READY` without a valid position, the last position kept). The code keeps
  the contract.
- **The scenario.** In READY, the `0x06` stream stopped for 2 s, the `0x05` current: `position_valid` becomes false
  (`session.c:705`), `f` returns `er link pos`, and `:GP#` returns the last position, without end, as if it were a measurement.
- **For the decision.** The same dilemma has already been settled for `:GT#`: "`0000#` as long as it is unknown, because
  Moonlite has no form for “unknown” (decision of the human)" (PROTOCOL.md § 4). The repository's INDI driver speaks
  Pinefeat (`f`), not Moonlite (`6_Driver/indi/`, `pinefeat_cef`); Moonlite clients are third parties (libindi's
  `moonlite` driver).

**The proof to require** (if the contract changes). The Moonlite expectations of `sim/test/test_host135.c` (`t_moonlite`) changed by
hand, READY without `0x06`, the resumption, OFF, the reconnection, `:GN#` with and without `:SN`; PROTOCOL.md § 4 in the same
commit.

**Proposed action: submit to the human** (plan § 6.7): keep the historical position (today's contract,
[D26]), or remove it and define the "unknown" reply. `0000#` is ambiguous with a real position 0, as for
`:GT#`.

## 4. The inaccurate comments and contracts: D1 to D9

For all of them: **the proof to require** is the mechanical proof that only comments change (the method of #806), the
suite green and the firmware build; no behaviour moves. **Proposed action: fix the text.**

### D1 — `components/store/store.c:4`

**Verdict: confirmed.** The text: "run by no host test (the tests have sim/store_sim.c, in memory)". Yet
`test_store` compiles the real `store.c` against a simulated ESP-IDF (`sim/test/programs.sh`, entry `test_store`;
`sim/test/test_store.c:1-2`), run by `run.sh` (`run.sh:24-25`, `:151-154`). It is the session tests that have
`sim/store_sim.c`.

### D2 — `components/store/CMakeLists.txt:4`

**Verdict: partial.** The text: "the board only; the host tests have their in-memory store (sim/store_sim.c)". That
this `CMakeLists.txt` serves only the board build is true. The second half omits `test_store`, which compiles `store.c`
on the host (D1).

### D3 — `components/session/cmd.h:7`

**Verdict: confirmed.** The text: the box "delegates […] the ring role to ring.c". `CMD_RING_SET` is served by
no case (`cmd.c:290`), is never deposited (`bsk_contract.h:66-67`); the role follows the switch, read in the `0x05`
(`ring.c:187`).

### D4 — `components/session/cmd.h:41-42`

**Verdict: confirmed, with no effect.** The text: "To be called only in READY, where no other request is in flight". The call
is in the `S_WATCH` step (`session.c:521`), which serves READY and RESTORING (`session.c:283`, `:323-324`). In RESTORING,
`cu.wait` is always false: `CUSTOM` is admitted only in READY (`cmd.c:177`), and RESTORING comes only at the end of a
start-up, which starts from POWERING, where the previous session is forgotten (`session.c:227-231`, `forget` -> `cmd_forget`,
`cmd.c:237-242`). `cmd_custom_poll` therefore returns false before touching TRANSACTION
(`cmd.c:216`).

### D5 — `components/host/host.c:50`

**Verdict: confirmed.** The text: `lt_op`, "CMD_LENS_CUSTOM, or CMD_FOCUS_STOP". `final` also sets it to
`CMD_SET_MARK` and `CMD_CLEAR_MARK` (`host.c:218-220`, called for `js` and `jx`, `host.c:423-424`).

### D6 — `components/host/host.c:855` and `:872`

**Verdict: confirmed.** `:855`: "`q`, its 0x1C held: no line was waiting for one before it"; `js` and `jx`
go through the same branch (`letter`, then `h.lt_wait`). `:872`: "`q`: the 0x1C has left"; it is also the `ok` of a
stored mark write. `include/bsk_host.h:46-48` already names all three: it is right, only these two
comments lag behind.

### D7 — `components/sensor/CMakeLists.txt:6-8`

**Verdict: confirmed.** The text: "A target whose table does not declare the bus calls nothing in sht40.c, which is
then not linked". There is only one table, the C3's, which declares the bus (`components/phy/pins.h:58-59`); any other
target does not compile (`pins.h:60-61`, `#error`), and `sensor_board.c` names the pins unconditionally
(`sensor_board.c:57`, `:63`, `:94`). The sentence describes a case that cannot exist.

### D8 — `components/host/host_usb.c:115`

**Verdict: confirmed.** The text: "256 bytes at most". The buffer is `USB_LINE_MAX` = 256 bytes (`host_usb.c:50`),
but a line keeps at most 255 of them before its NUL (`host_usb.c:154`: `len < USB_LINE_MAX - 1`); the 256th byte gets it
discarded. The bench, for its part, writes it right (`sim/fuzz/hote.h:25`, `RHOST_LINE_MAX` 255; `sim/fuzz/README.md`: "255 bytes at most").

### D9 — `include/bsk_store.h:52`

**Verdict: confirmed.** The text: "False if the queue is full: nothing is deposited". `bsk_store_request` also refuses
a key of `BSK_STORE_KEY_MAX` characters or more (`components/store/store.c:135`; `sim/store_sim.c:108` likewise).
No caller reaches it today: the mark's key has 13 characters (`mark.c:86-87`). **The guard is to be
kept**: it protects the copy at `store.c:136` into a 16-byte key. Only the text changes.

## 5. What this report did not do

- No fix: the firmware, the suite, `run.sh`, the CI and `7_Docs/` are unchanged. So are the stored cases of
  `sim/fuzz/cases/`: `replay-all` gives 37 cases, 0 discrepancy, before and after this delivery.
- The reproductions of C01 and C02 are in the bench (`sim/fuzz/repro_v1.c`, `repro_v1.sh`), not in the suite: they
  fail on the current code by construction.
- The clean-ups and the duplicated sources of truth (R, S, O, C06 to C13, C16 to C28) are for V2.
