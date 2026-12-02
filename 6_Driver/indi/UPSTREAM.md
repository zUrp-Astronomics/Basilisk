# Defects of the original Pinefeat driver

[Français](UPSTREAM.fr.md)

**Date** : 2026-10-04
**Dernière révision** : 2026-10-23
**Statut** : active — findings on upstream; fixed by `patches/fixes/0001` to `0008`: the reply returned as
read (15 characters, line end, L09-05), L09-08, L09-07, L09-09, the endless `Busy`, the repeated error, the reply
bounded in bytes and not in time, L09-04 in part; remaining: L09-03 against a Pinefeat adapter, and the part of L09-04 that no driver can fix on its own
**Référencé par** : `6_Driver/indi/README.md`, `6_Driver/indi/patches/fixes/PULL_REQUEST.md`

Upstream is `drivers/focuser/pinefeat_cef.{h,cpp}` of `indilib/indi` at commit
`1dd9b34f24df6fd74ed45be17823fc937e192b47` (v2.2.5, driver 1.1; `README.md`). Each entry names the function of the
upstream file, the symptom, and what the series of fixes does about it. The `L09-…` numbers are those of the static
audit of 2026-10-06 (batch 9); the entries that concern the serial read were checked against `indicom.c` of libindi
(1.9.9, then 2.2.5: `tty_nread_section` is the same there).

**The classification rule** (the author's decision): a fix changes only what the defect it names
describes, towards the behaviour upstream intended. Any other visible change is extension (`patches/basilisk/`). The
fixes hold for any controller, a Pinefeat adapter as well as our board; on 2026-10-19 they replaced the corrections
that our fork made only against our board or outside any series (decisions of 2026-10-04, of 2026-10-07 and of
2026-10-11). Each fix is shown by `test/test_driver.py`: its check fails on upstream and passes once the series is applied
(`README.md`, § "What the CI demonstrates").

## The reply returned as read — fixed by `0001`

Three symptoms of a single cause: `sendCommand` returns the bytes that `tty_nread_section` stored, and
`tty_nread_section` keeps the delimiter and writes no terminating zero when the reply fills the buffer.

- **A reply of 15 characters has no string terminator** (outside the audit). `sendCommand` reads at most `CEF_BUF`
  (16) bytes, `\n` included, into buffers of 16: a reply of 15 characters and its `\n` fill them, and `strstr`,
  `sscanf`, `setText` and the log read beyond. Our board returns one: `er range limits`, to `f<n>` and `f±n` outside
  the bounds (`7_Docs/PROTOCOL.md` § 2). Checked on libindi 1.9.9 (a pty, 2026-10-04): reading
  `er range limits\n` returns `TTY_OK`, 15 bytes and the `\n`, no zero behind them.
- **The line end stays in the texts shown** (audit R9): `FIRMWARE_VERSION` (`1.3\n`), `FOCUS_DISTANCE`,
  `RANGE_APERTURE`, and the log ("Detected firmware version 1.3\n.").
- **L09-05, `ERR_NC`**: `strcmp(res, "nc") > 0` is true for `nc\n` (the `\n` sorts it after `nc`), but also for any
  reply that sorts after `nc` (from `o` to `z`, `nd`…), logged as "lens is not attached" in place of its own text.

**Fix**: `sendCommand` replaces the line end (`\n`, and a `\r` before it: Pinefeat's ASCOM driver strips both,
`TrimEnd('\r', '\n')`, and we do not know which one the adapter sends) with the terminating zero, within `CEF_BUF`;
`ERR_NC` compares the whole reply with `nc`. No enlarged buffer: when `tty_nread_section` returns `TTY_OK`, its last
byte is the delimiter. Checks: `pf_texts`, `pf_nc_whole` (the defect shown on upstream), `pf_reply_of_15` (not played
on upstream: reading beyond the buffer gives no certain symptom there).

## L09-08 — `%d` for `uint32_t` values — fixed by `0002`

- **Where**: `moveFocusAbs` (`"f%d\n"`), `moveFocusRel` (`"f%s%d\n"`).
- **Symptom**: the format does not match the type. Within the bounds of the properties (0 to 32767), no visible
  effect; beyond `INT32_MAX`, the command would go out negative. `-Wformat` does not see it without
  `-Wformat-signedness`.
- **Fix**: `%u`. The commands sent within the bounds do not change; no check can show it.

## L09-07 — the aperture formatted without a decimal — fixed by `0003`

- **Where**: `initProperties`, `ApertureAbsNP[0]` and `ApertureRelNP[0]`, format `"%.f"`.
- **Symptom**: a client shows f/5.6 as `6`, f/1.8 as `2`, a relative third of a stop as `0`. The value sent is right
  (`setApertureAbs` writes `%.6g`), only the display rounds it.
- **Fix**: `"%.1f"`. A fix and not extension: only the format changes, towards what upstream displays (f-numbers).
  Check: `pf_aperture_format`.

## L09-09 — the second of `lastUpdate` paces nothing — fixed by `0004`

- **Where**: `TimerHit`, the constructor, `ISNewSwitch` (`CALIBRATE`).
- **Symptom**: `TimerHit` reads the state again only if a second has passed since `lastUpdate`, which is set only at
  construction and at `CALIBRATE`. A second later, the test is true at every pass of the timer (50 ms): `e` twenty
  times a second, and when still `e f r d a`, a hundred commands a second.
- **Fix**: `lastUpdate` set at each refresh; `CALIBRATE` keeps its delay. Check: `pf_cadence` (3 to 6 `e` required in
  4 s; upstream sent 77 in the trial of 2026-10-19).

## The `Busy` of a move or of `CALIBRATE` ends only with a successful read — fixed by `0005`

- **Where**: `TimerHit`, `updateProperties(pos, max, dist, aper)`, `ISNewSwitch` (`CALIBRATE`), `MoveAbsFocuser`,
  `MoveRelFocuser`.
- **Symptom**: a move sets the position `Busy`, an accepted `CALIBRATE` the position and `FOCUS_MAX`. Only
  `updateProperties` takes them out of it, and it is called only if `f`, `r`, `d` and `a` all answer once `e` is at
  `n`. A removed lens (`f` at `nc`) leaves them `Busy` for ever, and a client that waits for the end waits for ever.
- **Fix**: once `e` is at `n`, a read that fails turns to `Alert` those of these properties that are still `Busy`.
  Check: `pf_busy_ends`.

## The same position error in the log at each refresh — fixed by `0006`

- **Where**: `TimerHit`, `readFocusPosition`.
- **Symptom**: without a lens, `e` answers `n` and `f` answers `nc`: "Can't read focus position: lens is not
  attached." at each refresh, for as long as the lens is missing (78 lines in 4 s on upstream, in the trial of
  2026-10-19).
- **Fix**: logged the first time it comes, then only if the reply changes or after a position was read; each
  connection logs it again. Check: `pf_log_once`.

## The reply bounded in bytes, not in time — fixed by `0007`

- **Where**: `sendCommand`.
- **Symptom**: `tty_nread_section` waits up to `CEF_TIMEOUT` (3 s) for **each** byte and stops at `CEF_BUF` (16)
  bytes: its bound is in bytes. A device that sends, without a line end, one byte every 2 s (another device on the
  port, noise, a controller gone astray) holds the driver for tens of seconds per command, and the client with it;
  `pf_slow_line` shows it on upstream: the error does not come within the bound there. A fast stream, on the other
  hand, overflows the 16 bytes at once: upstream is not frozen by a stream, it is frozen by a trickle.
- **Fix**: the reply is read byte by byte against a single deadline, `CEF_TIMEOUT` after the command is sent: each
  byte is waited for only as long as remains of it (`tty_read_expanded`, to the microsecond). A reply that arrives in
  time is read as before, up to its delimiter and at most `CEF_BUF` bytes, with the same errors (`Timeout error`,
  `Read overflow error`). A fix and not extension: upstream gives `CEF_TIMEOUT` to the read; only the waiting beyond
  it changes. Check: `pf_slow_line` (one byte every 1.5 s, under the per-byte delay, above the deadline in total;
  upstream does not return the error within the bound).
- **Why before `0008`**: the stale line reads the rest of a line up to its delimiter; it does so within this same
  deadline. Placed after it, it would introduce an unbounded wait that the next patch would repair, which an upstream
  review does not accept (an earlier version of this fix did so: its loop waited 3 s per byte, and a
  stream without a line end froze the driver).

## L09-04 — a late reply taken for the next reply — fixed in part by `0008`

- **Where**: `sendCommand`.
- **Symptom**: a reply that arrives after the deadline (`CEF_TIMEOUT`, 3 s) stays on its way. `tcflush`, before each
  command and after each reply, discards only what has already been received: when it cuts a late reply in two, the
  rest arrives after it and is read as the reply to the next command. The protocol has no request-reply correlation.
- **Fix**: the input pending before a command is read and discarded instead of being flushed, which shows where it
  ends; if it ends in the middle of a line, the rest of that line is read and discarded before the reply. The input is
  no longer flushed after the reply: what follows it is left to the next command, which discards it in the same way.
  Check: `pf_stale_line`.
- **Its bounds**: the pending input is read only as far as it had been received at the start of the command (a
  `FIONREAD`, then that number of bytes, without waiting); the rest of the line is read within the reply's deadline
  (`0007`). A stream without a line end makes each command fail after `CEF_TIMEOUT`, and the driver carries on.
  Check: `pf_endless_line`, also played on upstream, which passes it (it overflows `CEF_BUF` at once): it is this
  fix's non-regression check, not the symptom of an upstream defect.
- **Its cost**: if the rest of a pending fragment never arrives (a controller stopped in the middle of a line), the
  reply to the next command is taken for that rest and discarded, and the command fails after `CEF_TIMEOUT`, as with
  no reply; the line is clean again for the command after it.
- **What remains**: a late reply that arrives **whole** after the next command was sent is taken for its reply. No
  driver can recognise it without correlation in the protocol; waiting for the line to go quiet would assume the
  longest delay of a Pinefeat adapter, which nobody here knows.

## L09-03 — the bounds of `r`: the low one ignored, the high one applied only after `CALIBRATE` — remains against a Pinefeat adapter

- **Where**: `readFocusMaxPosition`, `updateProperties(pos, max, dist, aper)`.
- **Symptom**: `r` returns `<min>-<max>`; `sscanf(res, "%*d-%d", &pos)` discards the minimum, and the absolute
  position keeps the minimum 0 from `initProperties`. The maximum enters `FOCUS_MAX` only if `FocusMaxPosNP` is
  `Busy`, which only `CALIBRATE` sets: at connection and at each refresh, `r` is read and its maximum ignored.
- **Stays as it is against a Pinefeat adapter** (the author's decision): its
  `r` carries a calibrated range, and nobody here knows what it returns before a calibration. Changing it would be
  guessing. Check of upstream: `pf_calibrate`.
- **Against our board, the extension** sets these bounds at each read and makes `CALIBRATE` read them again
  (`README.md`, "The bounds of `r`"): a new behaviour, reserved for `ext=1`, not a fix.
- **The minor rule stays**: upstream reads `r` only if the minor of `v` is at least 3, and no code bypasses it
  (the author's decision). Our firmware answers `1.3`: `r` is read.
