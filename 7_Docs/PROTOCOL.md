# Basilisk serial protocol

[Français](PROTOCOL.fr.md)

A single protocol over USB, byte-for-byte compatible with the INDI driver `pinefeat_cef`
on the letters `f r e a d s c`, and with Pinefeat's ASCOM driver on everything it sends,
`v e r f m c a` (§ 2.1) — `v`, for its part, returns the version of the board's firmware (§ 2) —, extended
by letters these drivers never send, with Moonlite as fallback and a "lab" namespace
in capitals. **No mode, no
negotiation, nothing persistent on the protocol side.**

## 1. Rules

1. **Line = message.** Request terminated by `\n` (`\r` ignored). Response: **one** line; a single exception, the
   dump of `CAPTURE DUMP` (§ 3.2), lab.
   A line of text (response, `*` log line) that the board wrote only in part to the USB is lost
   (`dropped`, `DEBUG`); its end of line is written at the head of the next line of text, which is therefore not glued to it.
   A Moonlite response (§ 4), without end of line, never receives one: interleaved, it stays as it is, glued to the
   cut line if need be.
2. **Dispatch on the first byte**: `:` → Moonlite (terminated by `#`, no `\n`);
   `A`–`Z` → lab; everything else → lowercase letters (driver contract).
3. **The board never speaks first.** No banner at start-up, no spontaneous
   line — except after `LOG ON` (lab), where `* …` lines are emitted.
4. **Responses to the letters the stock driver sends** (`f r e a d s c`, and `m<n>` of the ASCOM
   driver, § 2.1): ≤ 15 characters, frozen form ("stock" column below). `v`, which this driver also sends,
   is not frozen: it returns the version of the board's firmware (§ 2). The other letters
   respond as long as necessary.
5. **Errors**: `er <code> [tokens]`. Codes: `busy` (a command in flight, or for `q` the `0x1C` the board could not
   take; + `boot` during a start-up, `home` for `q` during homing, `move` for `b` during a move,
   `capture` a recording in progress, § 3.2), `range` (+ `num`, `nomark`, `ap` the aperture
   out of range, the limit or the expected form; `empty`, `full`, `stopped` the state of the recording, § 3.2), `nolens`, `fault` (the session in `fault`, § 7), `nocap` (alone, or
   + short capability: `ap` the aperture, `focal`, `custom`), `link` (+ what: `limits`, or the token of the failure,
   `timeout`, `bus`…), `refused`, `store` (`js`, `jx`: the mark was not stored in the board's NVS, § 2, line `j`). Never the substring `ok` in an error (the stock driver tests
   `strstr(res, "ok")`). `nc` is the "no lens" response of the stock letters `f r a d c` and of `m<n>` (the driver
   knows it); `er nolens` for the others.
   `er busy move`: a move is in progress (goto), a sequence does not start. On the board side, the token of
   `er link …` is that of the single enumeration of errors (`4_Firmware/include/bsk_err.h`), never a text.
6. **Poll, no push**: position, movement, aperture are read. The app reads `f`/`e` at 5 Hz.
7. **Nothing writes into the lens**: no command makes it possible to build an arbitrary payload
   or to reach a calibration or firmware write. The
   `bench_core` policy stays compiled behind everything that emits, as a last barrier.
   **One exception, only one** (the author's decision): `CUSTOM WRITE` (§ 3.1) writes into the
   flash of the **Samyang AF 135** the configuration of its Custom switch, and nothing else; `bench_core` lets it
   through only to the 135 (`components/bench_core/bench_core.c`, `svc135_allowed`).
   This policy is a whitelist, and what it does not list is refused. It admits the types
   `0x01` `0x03` `0x04` `0x07` `0x08` `0x09` `0x0A` `0x0B` `0x0D` `0x10` `0x1C` `0x1D` `0x3F`, towards any lens, and the
   channel `0x40`, 19 full bytes, only for the subcommands of § 3.1 ("The `bench_core` exception"), towards a
   recognised Samyang. A frame whose messages do not tile exactly by their sizes is refused; `0x14`,
   `0x15` (firmware update) and `0x16` are, like any other type.

## 2. Lowercase letters — driver contract

**Bytes are counted as in `7_Docs/E-Mount/protocol.md` § 0, the public reference**, everywhere in this document:
the **offset** *k* of a message is its *k*-th byte **after its type byte**, counted from 0 (offset 0 follows the
type; `msg[k + 1]` in the code); the **size** of a message counts its type byte (a `0x1D` is 5 bytes); a
position in the whole frame is "byte *k* of the frame", counted from 0 (`F0` at 0, the type of the first message
at 5).

| Letter | Request | Response (stock `f r e a d s c` = Pinefeat, frozen) | Errors |
|---|---|---|---|
| `v` | version of the board's firmware: `<maj>.<min>`, without suffix (by design): `PROJECT_VER` of `4_Firmware/CMakeLists.txt`, its only source, returned as is, in any state, lens or not. Outside the frozen set: the INDI driver `pinefeat_cef` reads the limits (`r`) only if the minor is at least 3, indilib's as well as ours (`6_Driver/indi/`), which keeps this rule: the board answers `1.3` so that they read them (the author's decision); under a minor 3, they would no longer read them, our extension driver included, and that is accepted. Pinefeat's ASCOM driver only logs `v` | `1.3` | — |
| `f` | position, in `ready` when it is valid (a `0x06` read, line `r`), whether its limits are known or not: the position is not subject to the limits (the lens may be on an end stop they exclude); without it — `ready` reached without any `0x06`, or their stream stopped (§ 7) —, `er link pos`, never a value | `16384` · `nc` | `er link pos` (no `0x06` read), `er busy boot`, `er fault` |
| `f<n>` | go to (absolute, steps). Requested while a move is being stopped (the `0x1C` of `q` or of `STALLED`, as long as the board watches it, § 3), the move is accepted (`ok`, `e` = `y`) but its `0x1D` only leaves at the end of this stop: the lens has acknowledged it or come to rest, or the board has abandoned its `0x1C` after the third send, 4.5 s at most after the first; no `0x1C` leaves after this `0x1D`. The wait counts neither in the one-second start delay, nor in the resends, nor in the stall (§ 3): they run from the `0x1D`. The limits also judge each send of the `0x1D` that follows the acceptance, at the end of this stop and at each resend (§ 3): the target out of the limits of line `r`, or these limits become unknown, and the board abandons the move (`g` = `stall`); at the end of a stop, nothing is emitted; at a resend, the `0x1D` already sent may have been received, and the lens is stopped as at a stall, by a watched `0x1C` | `ok` | `er busy` (a command in flight), `er busy boot`, `er fault`, `er range 65535` / `er range num`, `er range limits` (target outside the limits of line `r`, those the lens publishes in its `0x06` narrowed by 5 steps, or unknown limits, line `r`; refused before emission), `nc` |
| `f+n` / `f-n` | relative (computed in 64 bits) | `ok` | same, `er range 65535` if the result leaves 0..65535 (from the position read, nothing is emitted); `er range limits` if it leaves the limits (line `r`) |
| `r` | limits (pure read, no side effect): the limits the lens publishes in each `0x06`, offsets 7-8 and 9-10, **narrowed by 5 steps** on reading (low limit + 5, high limit − 5: the end stop is never reached); `er link limits` when they are unknown: as long as no `0x06` has been read; when, narrowed, they do not form a non-empty interval within 0..65535 (the low limit beyond the high one: unknown, never corrected nor clamped, as without a `0x06`, the position still being returned by `f`, and every goto refused); and when their stream has stopped: in `ready` (and during the return that ends a start-up), a stream of `0x06` stopped for 2 s (the duration of the loss, § 7) while that of the `0x05` runs makes the position and the limits unknown, as if no `0x06` had been read, until the next one. Nothing is measured or stored | `13723-30988` | `er link limits` (unknown limits), `er busy boot`, `er fault`, `nc` |
| `e` | moving, or a start-up in progress, from `powering` to `restoring` and in `recovering` (§ 7): `y` also during the return that ends a start-up (`boot_state=restoring`) | `y` / `n` | — (answers in any state: `n` without a lens and in `fault`) |
| `g` | result of the **last tracked move**: those of the `move_rc` of `DEBUG` (`f<n>`, `f±n`, `m<n>`, `jg`, `:FG#`, the short press of the barrel button; not the return that ends a start-up). `ok` arrived; `aborted` stopped by `q`; `stall` the board abandoned the move: stalled (`STALLED`: the board emitted a `0x1C`, § 3), or, at a send of its `0x1D` after the acceptance (the end of the stop it was waiting for, a resend: line `f<n>`), its target outside the limits of line `r` or these limits unknown; `unconfirmed` **unconfirmed stop**: the `0x1C` that ended this move (`q`, or that of `STALLED`), or the one that ended the previous tracked move and whose end this one was waiting for in order to leave (line `f<n>`), was neither acknowledged nor followed by rest after its third send, 4.5 s after the first (§ 3) — the motor's state is unknown, and this prevails: `aborted` or `stall` becomes `unconfirmed`; a `q` with no tracked move in flight changes nothing, nor does the stop of the return that ends a start-up; `-` none. Written at the end of each tracked move, `-` if this end happens outside `ready` (D2 dropped, loss); kept otherwise, leaving `ready` included, until the end of the next one: during a move, `g` returns the result of the previous one (`e` says whether it is in progress). A read: nothing is sent to the lens, nothing changes, in any state; `g` followed by anything else, an unknown line (`er nocap`). Outside the Pinefeat set: neither of its two drivers sends it | `ok` / `aborted` / `stall` / `unconfirmed` / `-` | — (answers in any state) |
| `a` | aperture range: the lens's response to the `0x08` of the init, offsets 0-1 (min) and 2-3 (max), codes 256·(Av+16) converted to f/ and rounded to the usual third of a stop; any lens, through the standard protocol; without a `0x08` read in the session, if one of its two codes is outside the domain the board converts, f/0.5 to f/256 (`0x0E00` to `0x2000`, bounds included), or if its minimum exceeds its maximum (the range is then unknown, never corrected, no resend is made for the response, and the starting setpoint is not computed on it), `er nocap ap` | `1.8-22` | `er nocap ap`, `nc` |
| `a5.6` / `a+1` / `a-0.3` | absolute / relative aperture (f/): relative from the aperture read back (line `o`), and when it is unknown (`o` returns `er link aperture`), `a+x` and `a-x` return `er nocap ap` without sending anything (`a<f>` does not read it); the setpoint goes out in each `0x03` of the loop (offsets 3-4 and 5-6), clamped to the range of `a`; f/1.8 at the start of each session, brought back into the range of `a` as soon as the lens has given it (its response to the `0x08`: f/4 for a lens that opens to f/4; `BF 11` for the Samyang AF 135, whose range starts at f/1.83); `er busy` during a move (a command in flight). Facing a lens that publishes its aperture at offsets 17-19 (the ring in native aperture, "The ring", below this table), the last gesture wins: `a<f>` holds as long as the ring does not move; at the first movement of the ring, the lens starts again from **its** aperture, not from that of `a<f>`, and the board copies it (by design: the board does not resynchronise it) | `ok` | `er range ap` (outside the range ± 0.05; the range is read with `a`), `er range num` (NaN, inf refused), `er busy …`, `er nocap ap` (no range; `a±x` with no aperture read back) |
| `d` | focus distance: not served, the board knows it for no lens | `-` (unknown; Pinefeat form: `1.25` / `inf` / `-`) | `nc` |
| `s<n>` | speed (Pinefeat) | `ok` | ignored |
| `c` | in READY, `ok` without sending anything to the lens, no sequence (`e` stays `n` outside movement); outside READY, like `f<n>`: `nc`, `er busy boot`, `er fault`. The limits of `r` are those the lens publishes, there is nothing to measure; the `ok` is for Pinefeat's ASCOM driver (§ 2.1) and for the original Pinefeat INDI driver, which requires `ok` to `c` and waits for `e` to answer `n`; it rereads `r` afterwards only if the minor of `v` is at least 3 (line `v`). Homing happens only at start-up | `ok` | `er busy boot`, `er fault`, `nc` |
| `cm` | not served, an unknown line | `er nocap`, in any state | — |
| `o` | current aperture (reported by the lens): offsets 0-1 of the `0x05`, clamped to the range of `a`; `er nocap ap` without a range; `er link aperture` when it is unknown — no `0x05` read, their stream stopped (§ 7), or a code outside the domain of line `a`, never corrected nor clamped —, never a value brought back into the range | `5.6` | `er nocap ap`, `er link aperture` |
| `l` | focal length: not served | `er nocap focal`, in any state | — |
| `m<n>` | go to `n` (absolute, steps) — the `Move` of Pinefeat's ASCOM driver (§ 2.1) —, **exactly like `f<n>`**: `n` digits, same limits, same refusals, same `ok`, same `nc` without a lens, same tracking (`e`, `move_rc` of `DEBUG`). `m` followed by anything other than a digit (`m`, `ms`, `mg`, `mx`, `m+5`): an unknown line, `er nocap`, in any state; the mark is on `j` | `ok` | `er busy`, `er busy boot`, `er fault`, `er range 65535` / `er range num`, `er range limits`, `nc` |
| `j` / `js` / `jg` / `jx` | **mark** (its letter, `j`, which neither of the two Pinefeat drivers sends): a chosen focus position, remembered **in the board** (NVS, per lens and per focal length — nothing is written into the lens). `j` reads it, `js` sets it at the current position, `jg` goes to it (limits applied), `jx` clears it; any other line starting with `j`: `er nocap`. The **barrel button** does the same, decided on release: < 1 s = `jg`, 1 to 4 s = `js` (the long one to write: no overwriting by mistake; its `* btn` line, § 3, gives the result of the write, like the response to `js`), ≥ 4 s = nothing; never during a sequence, and a press born during a homing (button held at power-up) is forgotten at its end. The NVS key: namespace `mark`, offsets 0-1 and 9-10 of the `0x07`, offset 0 of the response to the `0x08`, the nominal focal length of the `0x05` rounded to the mm; the value also carries the direction of the last position change seen in the `0x06` before setting, read back as unknown from a value stored without it; `js` within the limits of line `r` (`er range limits`, unknown limits too); `er nocap` without identity (no `0x07`); `er busy` during a move, during the write of another gesture (`js`, `jx`, the long press), or if the write cannot be taken (nothing changed); `js` and `jx` respond when the NVS write is finished, 2 s at most after the line: `ok` once stored, and `j` then returns it; `er store` if it failed (`* mark … store=er`, the stored mark remains) or is not finished within 2 s; never `ok` before. During the write, `j` returns the previously stored mark (`-` without one): `j` always returns what is stored, never a write in progress; a write finished after its 2 s, stored, is returned by `j` as soon as it is. A read in error, or a stored value unreadable: `* mark … load=er`, no mark, with no new attempt; `j` returns `-` as long as the mark of a new lens or a new focal length has not been read back. The button: offset 64 of the `0x05`, bit 3, on any lens that publishes it; in `READY` only, a press begun elsewhere is forgotten; a press whose observation is interrupted (a `0x05` read without offset 64, or more than 100 ms between two `0x05` that carry it, loss of the stream included) is forgotten until its release, even if held throughout (`why=lost`: press again); during a move, ignored; its goto (short) goes through the admission of `f<n>` (limits, `e`, `move_rc` of `DEBUG`); each release in the log (`* btn`). The board returns on its own to the mark at the end of each start-up that is not a resume (§ 7: a resume targets the last position), with the approach that `jg` and the short press do not have; nothing is written to the NVS there | `16340` / `-` · `ok` | `er range nomark`, `er range limits`, `er busy …`, `er nocap` (without identity), `er store` (`js`, `jx`: not stored) |
| `i` | identity: **the name the lens gives itself**, response to the message `0x3F` requested in the init, just after the `0x07` (300 ms): 64 characters at most, trailing spaces removed, rejected if it contains a byte outside `0x20`..`0x7E` or a `"`; forgotten on a lens change. **Fallback**, without a name (no response within 300 ms, name empty or rejected): the ExifTool name of the LensType2 code (`0x07` offsets 9-10, table `lens_names.c` generated from `Sony.pm` by `4_Firmware/gen_lens_names.py`); a code absent from the table: `#<code>`, in decimal; without a `0x07` read: `-` | `SAMYANG AF 135mm F1.8` (`0x3F` name) · fallback: `Sony FE 24-105mm F4 G OSS` · `#8` (the 135, absent from the table) | `er nolens` |
| `n` | module serving the lens: not served | `er nocap`, in any state | — |
| `w` | lens firmware: not served | `er nocap`, in any state | — |
| `h` | homing: not served (homing happens only at start-up, § 7) | `er nocap`, in any state | — |
| `u` / `ux` / `uf` / `ua` | role of the ring: not served, unknown lines; the role follows the lens's switch, no line forces it (that would be reversing the switch); it is readable in `t` (`ring`, § 5) and in the log (`* ring`, § 3) | `er nocap`, in any state | — |
| `k` / `k<n>` | the **status LED ceiling**, in percent of the full duty cycle. `k` reads it; `k<n>`, `n` from 0 to 100 (digits only), sets it: every LED pattern is scaled (100 % of a pattern = the ceiling), `0` turns it off. In any state, lens or not; nothing is sent to the lens; **nothing is stored**: 100 at each start-up of the board, the driver sends it again on connection | `100` · `ok` | `er range 0 100` (outside 0 to 100, or unreadable) |
| `q` | stop. In `READY`, the `0x1C`, even without movement, and the move in progress stopped (`move_rc=aborted`); during the return that ends a start-up (`boot_state=restoring`, § 7), the `0x1C`, the return stops, `boot_state=ready`, the position read from the lens; in the other states, `ok` without emitting anything. A cancellation is not a failure, nothing is resumed on its own. In `READY` and in `RESTORING`, the response tells the emission of the `0x1C`: `ok` once sent; `er link <token>` if it could not be emitted (`er link bus`); `er busy` if the board could not take it, its queue of pending emissions full (nothing is attempted). The move in progress is stopped in every case (`move_rc=aborted`), and the return left (`boot_state=ready`). Deposited between the `0x03` and the `0x04` of the loop, the `0x1C` waits for the `0x04` (1.5 ms at most) and leaves right behind it, or in its place if the `0x04` does not leave: the response waits for this departure — `ok`, or `er link <token>` if it fails — and no other line is served meanwhile (one response per line); the loop stopped before (the lens removed, a loss, the session left), it does not leave: `er link aborted`. During a homing, `er busy home`: nothing is stopped, nothing is emitted; a homing is the pilot's (`boot_state=homing`) and the `0x10` of the init (`boot_state=identifying`, from its send to its response or its deadline). A move requested after `q` leaves at the end of this stop (line `f<n>`); a second `q` during this wait stops it like any move (`move_rc=aborted`), and its `0x1D` never leaves | `ok` | `er busy home` (homing is not interrupted), `er link …` (the stop could not be emitted: `bus`, `aborted`), `er busy` (the stop could not be taken) |
| `p` / `pl0` / `pl1` / `pm0` / `pm1` | power supplies, one rail: not served | `er nocap`, in any state | — |
| `p0` / `p1` | cut / restore the lens's power supplies; `p0` **keeps** the power cut (no start-up as long as `p1` or `b` has not been issued, `t` → `power_off=1`); `p1`, accepted in any state, acts only where it restores: in `off` (after `p0`, the start-up begins; without a lens, it will begin on insertion) and in `fault` (re-arming, like `b`). Elsewhere (`ready`, a start-up or a resume in progress) the power supplies are established: `ok`, **without effect** — nothing is forgotten, nothing restarts, the focus does not move, a move in flight continues; it is `b` that restarts | `ok` (without effect on established supplies) | `er busy boot` (`p0` during a start-up), `er busy` (a command in flight) |
| `b` | restart the lens (forget, power, full sequence; asynchronous, `e`=`y` meanwhile) | `ok` | `er busy …` |
| `z` | the **board's sensor** (board v1.0: an SHT40, `4_Firmware/components/sensor/`): the air temperature in °C, its relative humidity in %RH, then the **condensation threshold on the optics** in °C, three numbers with two decimals separated by a space, the humidity clamped to 0-100 (the sensor's datasheet, § 4.5). The threshold is computed by the board, from the measurement: **the dew point when it is positive or zero, the frost point when it is negative** (below 0 °C, it is frost that forms, at a threshold higher than the dew point over water); its sign therefore tells which of the two it is. The formulas are those of the WMO CIMO guide (WMO-No. 8, part I, chapter 4, annex 4.B), without the air pressure, which cancels out; the sensor's humidity is taken there as relative to water at any temperature, the WMO convention (its datasheet does not say: assumption); rounded to the hundredth. **The threshold is `-` when it is not defined**: humidity at 0 (no vapour); air above 60 °C, or a frost point below -65 °C (very dry air), outside the domain of these formulas. **`-` alone when the measurement is unknown, never a number**: before the first successful read; when the last read failed (the sensor silent, a wrong checksum, the bus stuck and the board unable to free it); when the last successful read is more than 3 s old. The board reads the sensor once per second, without its built-in heater; a failed read is redone once after the bus has returned to idle, then the measurement is unknown until the next one that succeeds. It does nothing else with it: no compensation, no action on the threshold (Ekos decides how the temperature is used, by design). In any state, lens or not; nothing is sent to the lens; `z` followed by anything else, an unknown line (`er nocap`). Outside the Pinefeat set: neither of its two drivers sends it | `21.37 48.02 9.91` (dew point) · `-3.05 87.50 -4.27` (frost point) · `-0.50 0.00 -` · `-` | — (answers in any state) |
| `x` | the **board's last restart**, for a driver (`DEBUG` is not for a driver, § 3): its cause, then the time elapsed since it, in milliseconds, separated by a space. The cause is the `reset` token of `DEBUG`, the same one: `poweron`, `sw`, `panic`, `int_wdt`, `task_wdt`, `wdt`, `brownout`, `usb`, `jtag`, `unknown` (§ 3). The time is the board's clock since this restart (`esp_timer_get_time` of ESP-IDF, "time since boot"), truncated to the millisecond, on 64 bits (it does not wrap to 0 after 49.7 days); it starts again from 0 at each restart, whatever its cause: two responses whose cause differs, or whose time has gone back, come from two start-ups of the board, two restarts with the same cause included. In any state, lens or not; nothing is sent to the lens; `x` followed by anything else, an unknown line (`er nocap`). Outside the Pinefeat set: neither of its two drivers sends it | `task_wdt 73412` · `poweron 1250` | — (answers in any state) |
| `t` | state of the board, one `key=value` line | see §5 | — |

A driver does not know a letter → it does not send it. A Pinefeat board does not know
a letter → it answers `er`: that is how our driver knows whom it is talking to. `t` says so
at the head, `ext=1` (§ 5); to a Pinefeat board, `t` returns `er`.

**Recognised Samyang.** A Samyang is recognised by its `0x3F` name, starting with `SAMYANG ` or `LK SAMYANG `, or by its
LensType2 (`0x07` offsets 9-10) among 8, 9, 12, 13, 20, 21, 23, `0xC938`, `0xC93A`; the response `03 70` of the `0x07` is
not enough (the Tamron F051 gives it too), and no message of channel `0x40` leaves before recognition. The Samyang
AF 135 is the recognised Samyang with LensType2 8. Recognition decides the `0x08` of the init (§ 3, `* std … step=08`) and the
channel `0x40` (§ 1, rule 7; § 3.1).

**The ring.** The role of the lens's ring follows its switch, on any lens that publishes offset 62 of the `0x05`
(bits 0-1: `01` AF position → aperture, `03` MF → focus; the Sony's AF/MF switch, the Samyang's Custom, M1 = `01`) — a
Sony in AF position also has its ring on the aperture. In the aperture role, bit 1 of offset 3 of the `0x04` is set
(the lens releases focus), and the ring drives the aperture: two pulses in the same direction (offset 60 of the `0x05`, `FF` towards
open, `01` towards closed; it alone: offsets 32 to 38 of the `0x06`, non-zero when one turns the ring of a Sony in
AF position, are the velocity trace of the measured focus position — the expression is weiziqian's,
`https://github.com/weiziqian/E-mount-protocol-RE`; its servo loop jittering —, not the ring)
make a third of a stop (a change of direction starts again from zero, a pause of 400 ms closes the gesture; three thirds per
second at most: a third due less than 1/3 s after the previous one is lost, never applied later, and nothing moves
when the ring stops), or the aperture the lens publishes (offsets 17-19) is taken when it changes (a code
outside the domain of `a` is not an aperture: unknown, neither taken nor kept; the next one is compared with the last
valid published aperture); the setpoint follows the path of `a<f>` (clamped to the range of `a`, in the `0x03`), in
`READY` only, never during a move nor, after it (arrived, `q`, deadline), before offset 60 has
returned to 0 (there it is the movement byte); without a range from `a`, nothing; `ring=-` as long as offset 62 is not
published; neither `'W'` nor channel `0x40`. Focus and aperture remain controllable by the letters in every case. The board
presents itself to the Samyang as a modern body, the `0x08`
of the init carries `0x06` (§ 3, `* std … step=08`); the switch follows the configuration the lens keeps in its flash
(APERTURE, AF or MF for each position; factory M1 = AF, M2 = APERTURE), which nothing forces (it is read and written with
`CUSTOM`, § 3.1); the role of the ring follows offset 62 whatever this configuration.

### 2.1 Pinefeat's ASCOM driver

Pinefeat's ASCOM driver is
public (https://github.com/pinefeat/cef135, `PinefeatCEF/FocuserDriver/FocuserHardware.cs`, GPL v2; read, nothing is
taken from it). What it sends, what it expects, what the board returns in `READY` (outside `READY`, the line of § 2):

| It sends | It expects | The board returns |
|---|---|---|
| `v`, on connection | a string, logged | the version of the board's firmware (`1.3`) |
| `e` | exact `y` = moving, otherwise stopped | `y` / `n` |
| `r` | split on `-`, the integer of the last piece = the maximum step | `<min>-<max>` (`13723-30988`) |
| `f` | `int.Parse` of the response = the position | an integer alone (`16384`) |
| `m` + position (`Move`, absolute, `Math.Max(0, Position)`) | exact `ok`, otherwise an exception | `ok` (like `f<n>`), otherwise an error `er …` / `nc` |
| `c` | exact `ok` | `ok`, nothing sent to the lens |
| `a` + aperture, in the format `0.0####` (`a2.8`, `a22.0`) | exact `ok` | `ok` |
| `a` | the range, except a response starting with `er` or `nc` | `<min>-<max>` in f/ (`1.8-22`) |

It sends neither `Halt` (not implemented) nor anything for temperature compensation. It sends no letter of the mark
(`j`) nor any other letter of § 2. Played by `4_Firmware/sim/test/test_host.c:t_ascom`, responses written by hand.

## 3. Capitals — lab (never a driver)

| Command | Role | Response |
|---|---|---|
| `LOG ON\|ALL\|OFF` | log, in `* …` lines (below) capped at 30 per second, the transitions counted separately (30 per second too, below): transitions, sequences and non-periodic frames; `ALL` adds the periodic ones (0x02, 0x03/0x04, 0x05/0x06). Events go through an 8 KB ring buffer drained by a background task: never a task blocked by the USB; ring buffer full = lines lost, counted in `dropped` (`DEBUG`) — normal under `ALL`. Under `ALL`, each frame, outside the cap, in diff form ("`LOG ALL`", below). Case-insensitive words; any other argument: `er range LOG ON\|ALL\|OFF` | `ok log=1 all=0` |
| `DEBUG` | the board's diagnostics, on one line, in any state, nothing sent to the lens; the exact line, without argument (`DEBUG …`: `er nocap`). `reset`: the cause of the board's last restart (`poweron`, `sw`, `panic`, `int_wdt`, `task_wdt`, `wdt`, `brownout`, `usb`, `jtag`, `unknown`; the same as that of `x`, § 2, which a driver reads) — `task_wdt`: the task watchdog restarted the board, because a task it watches (the session, the lens reception, the mark store, or, starved, the system's idle task) did not feed it for 10 s; a frozen board restarts instead of going silent, the lens cut and resumed as at power-up, then brought back to its last position (§ 7, a resume); `panic`: the board stopped on an error it must never meet (an assertion, such as a VD the board cannot produce, or a task that cannot be created), then restarted; `dropped`: the log lines lost since this restart (the ring buffer full, a failed write to the USB, the cap of 30 lines per second or the transition count); `move_rc`: the result of the last finished move requested by the host (`f<n>`, `f±n`, `m<n>`, `jg`, `:FG#`) or by the short press of the barrel button — `ok`, the token of the failure (`stall`, `aborted` by `q`, `timeout`…), `-` none, or forgotten when the session has left `ready`; the return that ends a start-up does not count in it; `refused`: the frames refused by `bench_core` since this restart (nothing of them is emitted; each is also in the log, `* refused`, below). Then the measurement of the board's real time, since this restart, a bench diagnostic tool (no driver reads it); counting changes nothing: `evq_drop` the reception events (frames, errors, edges of LENS_CS and VD, bounces of XDETECT, changes of the rails' FAULT) discarded because their queue was full, the oldest in favour of the new one; `ev_back` the events the session received dated before the previous one, `ev_back_us` the largest of these gaps, in µs; `tx_wait_us` the longest wait for the end of transmission of a frame to the lens, in µs: this wait alone, from handing the bytes to the UART driver to the end of their sending on the wire (the frame's time on the wire, plus what interrupts the board during that time); neither the guards of `BODY_CS` (40 µs on each side), nor handing the bytes to the driver, nor a frame the board did not write count in it; `tx_timeout` the waits that reached their 100 ms deadline, and the frames the board did not write because the previous one had not yet left (each, a failed emission); `pair_late` the `0x03`/`0x04` pairs one frame of which was discarded outside its window, one at most per pair (§ 6): the frame is discarded when the board's step that serves it began more than 2 ms after its deadline (VD + 8.6 ms, VD + 10.1 ms). The lateness is judged against the instant this step begins (the clock read just before it), not against the emission: neither the time spent in the step before the frame, nor the emission itself count in it, and `pair_late` at 0 does not say that each frame left less than 2 ms after its deadline; `pair_late_us` the largest of these delays, start of the step minus deadline, in µs. Then the stack margin of each task of the board: the smallest space left free on its stack since this restart, in bytes (`stack_session` the session and this line, `stack_phy` the lens reception, `stack_usb_rx` the USB reading, `stack_store` the mark store, `stack_journal` the log); a margin close to 0 heralds a stack overflow, which restarts the board (`reset=panic`). Then the activations of the FAULT of each lens rail since this restart, `fault_motor` the motor rail, `fault_logic` the logic rail: the switch of each rail of board v1.0 (a TPS2552) raises it on an overcurrent held more than 5 to 10 ms, an overtemperature or a reverse voltage, and releases it as soon as the fault ceases; the board counts each activation, even brief, whether its `* rail` line (below) was lost or not, and does nothing else with it: it cuts nothing, and `t` says nothing of it. Then `stack_sensor`, the stack margin of the task that reads the board's sensor (`z`), like the other margins. This task runs below all the others, the session included: a pair it delayed would be counted in `pair_late`, like any other; `pair_late` at 0 on a board whose `z` returns values says it delayed none. Then `nvs`, the state of the board's NVS (where the mark is stored, `j`), fixed at this restart: `ok` healthy; `erased` erased at this restart, then healthy — the board erases it when it cannot read it back (no free page left, or the format of another ESP-IDF version), and all the stored marks are lost; `er` broken (its initialisation, its erasure or its reinitialisation failed): no mark is read (`* mark … load=er`) nor written (`store=er`). In every case the board carries on, without a mark if the NVS does not return it: nothing else changes, nothing restarts. Then, at the end of the line, the board's heap, in bytes: `heap_free` its free bytes at this instant, `heap_min` the smallest number of free bytes since this restart (`esp_get_free_heap_size` and `esp_get_minimum_free_heap_size` of ESP-IDF); a `heap_min` close to 0 heralds an allocation that will fail, which stops the board (`reset=panic`). The recording buffer (§ 3.2) is not counted in it: reserved when the firmware is built, it is never taken from the heap | `ok reset=poweron dropped=0 move_rc=- refused=0 evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=<n> stack_phy=<n> stack_usb_rx=<n> stack_store=<n> stack_journal=<n> fault_motor=0 fault_logic=0 stack_sensor=<n> nvs=ok heap_free=<n> heap_min=<n>` (the margins and the heap, measured by the board) |
| `CAPTURE START` / `CAPTURE STOP` / `CAPTURE DUMP` | the **recording** in RAM of what `LOG ALL` would write, with neither cap nor loss, then its dump on demand, at the reader's pace. Detail: § 3.2 | `ok size=114688` · `ok lines=<n> bytes=<b>` · the head of the dump, `ok capture lines=<n> bytes=<b> full=0` |
| `CUSTOM READ` / `CUSTOM WRITE <h><b>` | the configuration of the Custom switch of the **Samyang AF 135**, stored in its flash — read, or **written** (the exception of rule 7). Detail: § 3.1 | `ok 00 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00` |

Any other line starting with a capital: `er nocap`.

`*` lines (only after `LOG ON`): `* rx <t> <hex>` (frame > 64 bytes: pieces `* rx <t> +<off>/<len>#<id> <hex>`,
`id` = frame number, identical on all its pieces), `* tx …`, `* rxflood <n>`,
`* refused <t> <hex>` at each frame `bench_core` refuses, nothing of it being emitted: the frame as it would have left,
like `* tx` (in pieces `+<off>/<len>#<id>` beyond 64 bytes), whether it was requested alone or held between the
`0x03` and the `0x04` of the loop and refused at its departure behind the `0x04`; under the cap of 30 lines per second, under
`LOG ON` as under `LOG ALL` (never in diff form); each refusal is also counted in `refused` of `DEBUG`, log off
included.
`* session <t> <state>` at each transition of the session (`boot_state`, § 5; in `fault`, followed by the token of the
reason), `* motion <t> <state>` at each transition of the motion (`idle`, `planning`, `commanded`, `moving`, `settling`,
`arrived`, `stalled`, `aborted`). These transitions and the `* restore` lines (below) do not go through the cap
of 30 lines per second and do not count in its window: they have their own count, 30 per second, which a
start-up or a resume never reaches (at most 15 lines) and which only host commands in a loop reach
(`b`, `p0`, `f` then `q`…); beyond it, lost and counted in `dropped` (`DEBUG`). `* lens <t> 0x05[<off>]=<hh>` at each
change of offset 62, 64 or 66 of the `0x05` (the first of each session included), raw value in hex, never one line
per frame; `* ring <t> mode=aperture|focus source=0x05` at each change of the ring's role (the switch).
`* ring <t> gesture pulses=<n> thirds=<m> frames=<k> capped=<c>` at the end of each
gesture of the ring in the aperture role, closed by a pause of 400 ms or by a change of direction (one line per direction):
`<n>` the signed sum of offset 60 of its `0x05` (positive: towards closed, `01` on the 135), `<m>` the
thirds of a stop that changed the setpoint during it (0 at the edge of the range, or without one), `<k>` its `0x05` whose
offset 60 was not zero, `<c>` the thirds the cap of three per second lost;
a gesture is also closed at its 4096th `0x05` whose offset 60 is not zero (`frames=4096`, more than a minute without a
pause, a faulty stream, never a hand gesture), and the next one starts again from there, without changing the setpoint;
a gesture interrupted by a change of role is forgotten without a line;
outside the cap of 30 lines per second, and not counted in its window (only the full ring buffer loses it).
`* btn <t> press=short|long|held result=ok|er|ignore[ why=<token>]` on
release of the barrel button (`held`: 4 s or more, without effect; `er`: the token of the refusal, `nomark`, `limit`, `busy`…,
or `store`, the long press's write not stored; `ignore`: the state in which the press began, `homing`…, `busy`, a
move in progress, or `lost`, the observation of the button interrupted during the press, § 2, `press` then giving the duration
seen and not that of the press); the long press, at the end of its NVS write (2 s at most, like `js`); `* mark <t> set key=<key> pos=<n> dir=inc|dec|unknown`, `* mark <t> clear key=<key>` (the stored mark, set or cleared, at the end of
its write), `* mark <t> store=er key=<key>` (the NVS write failed),
`* mark <t> load=er key=<key>` (the NVS read failed on an error, the NVS broken for example, `nvs` of `DEBUG`, or the stored value
is unreadable, its bits 24-31 not zero, written by a more recent firmware for example:
the key stays without a mark, and `js` overwrites an unreadable value; a key never set, new board included, is an absence, without a line).
The return at the end of start-up (§ 7), each line after the `* session` line of its
transition: `* restore <t> mark=<n> dir=inc|dec|unknown x=<X> path=direct` or `… path=overshoot via=<n>` on entering
`restoring` (the mark, its stored direction, the overshoot X, the path: straight to the mark, or first to `<n>`); `pos=<n>` instead
of `mark=<n>` when the target is the last position of a resume (`dir`: the direction of its arrival);
`* restore <t> end=arrived|stop|stall|changed|recovering|off|powering` on its exit (on the mark, `q`, stalled, another nominal
focal length or other limits read, loss, D2, `b`);
`* restore <t> skip=nomark|storeer|timeout|limit[ mark=<n>| pos=<n>]` when a start-up ends without it (no stored mark;
its NVS read in error or its value unreadable, `* mark … load=er`; not returned within 500 ms; the mark, or the last position, `<n>`
outside the limits of `r`, or they unknown).
The presence contact XDETECT (D2): `* xdetect <t> absent` on its drop, `<t>` the instant
the board cut the lens's rails and set its lines to idle, 2 ms after the first edge of the drop, D2
still absent (a shorter drop is a bounce, nothing is cut, `* xdetect <t> bounce`, `<t>`
the 2 ms deadline, under the cap of 30 lines per second, without duration: the board sees only the falling edges);
`* xdetect <t> present` on
confirmed insertion (D2 held 300 ms). They alternate, each before the `* session` line of the transition it causes
(`off`, `powering`), if there is one. They do not go through the cap of 30 lines per second (only the full ring buffer
loses them).
The FAULTs of the lens rails (board v1.0 only; see `fault_motor` and `fault_logic` of `DEBUG`): `* rail <t> motor|logic fault|ok cmd=on|off` at each change of a rail's FAULT, `fault` raised, `ok` released; `<t>` the instant
the board saw it; `cmd` the state in which the board was commanding this rail at that instant (`off`: cut, by the session or
by the drop of XDETECT). A FAULT raised and released before the board reads it gives its two lines at the same
instant, `fault` then `ok`; released then raised again, `ok` then `fault`. Under the cap of 30 lines per second
(a switch in thermal cycling would write one per cycle): the lost lines are counted in `dropped`, the
activations all in `fault_motor` and `fault_logic`. The board does nothing else with them.
The board's sensor (`z`, § 2): `* sht40 <t> ok` when its measurement becomes known, `* sht40 <t> lost why=nack|crc|bus|stale`
when it becomes unknown (`nack`: the sensor did not answer; `crc`: a wrong checksum; `bus`: the bus
stuck, which the board could not free; `stale`: no successful read for 3 s); `<t>` the instant the board
notices it. One line per change, none as long as the measurement stays known, or unknown: a board whose sensor has
not answered since its start-up writes none (`z` returns `-`). Under the cap of 30 lines per
second.
A one-off message resent as is (three sends in total at most; only those for which a second
send can change nothing if the first was received): `* resend <t> msg=<hh> n=<k> why=<token>` at each resend (`<hh>` the
type in hex, `<k>` the number of the send, 2 or 3, `<token>` the cause: `timeout`, its deadline; `bus`, its failed
emission; `framing`, a response too short for what the init reads of it, § 7; a reception error during the wait
is not one, § 6); `* resend <t> msg=<hh> giveup why=<token>` when the third has not succeeded
either, then the board does what it did without resend. Resent: the init requests `0x07`, `0x3F`, `0x08`, `0x0B`,
`0x09`, `0x0D` (the `0x0A` and the `0x10` never; the `0x01` keeps its three attempts and the soft reset, without a line); the `0x1D`
of a move, only when the lens has neither started nor acknowledged within 1 s (after a `0x1D` that may have been received twice, a
resend or the deferral of a failed `0x04`, § 6, the acknowledgement `1D 00` does not count), where, without resend, the board would conclude a stall: the
same `0x1D` and a new second, the stall (`STALLED`) at the end of the third, 3 s after the first send (a
tracked move whose target is no longer admitted by the limits at a resend is not resent: stalled at that instant, without a
`giveup` line, line `f<n>`, § 2); the `0x1C`
of `q` (sent; `ok` does not change, it is the result of the first send), and the one the board emits on its own at the stall
of a move (`STALLED`, the return that ends a start-up included; watched even if it could not leave: nobody requested it,
nobody receives its result), when the lens has neither acknowledged it nor come to rest within 1.5 s: the same `0x1C`, a
new window of 1.5 s; after the third, `* resend <t> msg=1C giveup why=timeout` reports the unconfirmed stop; if this `0x1C` ended a tracked move (`q` that stops it, a following `q` during
this watch, or its `STALLED`), `g` returns `unconfirmed` (§ 2). A move requested during this watch
waits for it: its `0x1D` only leaves at its end, the stop confirmed or the `0x1C` abandoned, and the `0x1C` may be resent
until then, never after it; neither the resend of this `0x1D` nor its stall run during the wait (line `f<n>`, § 2). The
end of the session stops the watch.
A reception error:
`* rx <t> err=<token>` without bytes, or `* rx <t> err=<token> n=<n>[ omitted=<k>] <hex>`
— `n` received bytes discarded in one stretch, the first ones (256 at most, `k` omitted beyond), in pieces
`+<off>/<len>#<id>` beyond 64 bytes: `err=framing`, no valid frame (stray byte, invalid frame,
frame start without continuation for more than 20 ms); `err=bus`, an error of the UART driver (overflow, framing
error, parity error, break), which empties the reception: the received bytes that no frame took and not yet reported
— the discarded bytes that were awaiting their `err=framing` (they will not get one), then a frame start that was awaiting its
continuation —, none if there were none, nor for a lost edge of LENS_CS or VD. A byte is reported only once.
The reception reads a stream, without splitting on LENS_CS. A reception error costs only the frame it hits:
it terminates no request (§ 6).
The board listens to the lens only while its lines are driven: from established rails, during `powering` and before the
handshake, until they are set to idle (`off`: p0, D2 dropped; a resume leaves them driven). Outside that, its
reception line is not read: nothing of it is logged (neither frame, nor `err=framing`, nor `err=bus`) nor counted, and a byte
received before enters no frame read afterwards. A lens that has just been cut, and is discharging, therefore produces
no `* rx` line.
The handshake, at its end: `* std <t> step=handshake result=ok lens_cs_up_us=<µs>`
(LENS_CS seen high `<µs>` after BODY_CS high, 0 if it already was, then fallen),
`result=LENS_CS_never_high` (the deadline for its rise expired) or `result=LENS_CS_stuck_high lens_cs_up_us=<µs>` (seen high, the deadline for its fall expired); the `0x01` leaves in all three cases.
The `0x08` of the init, at its send, once per init (not at its resends):
`* std <t> step=08 body_flags=<hh> samyang=yes|no` — `<hh>` its offset 0 in hex (`06` for a recognised Samyang, `00`
otherwise), `samyang` the recognition at that instant (`0x3F` name or LensType2 of the `0x07`, § 2, "Recognised Samyang"); outside the
cap of 30 lines per second, and not counted in its window (only the full ring buffer loses it).

**`LOG ALL`.** Every frame emitted or received, of any type, is written, in order, with its instant
in milliseconds, outside the cap of 30 lines per second and without counting in its window; the other lines keep their
rules (the reception errors `* rx <t> err=…` too: under the cap). Under `LOG ON`, nothing changes. A frame is written
in one of two forms:

- **whole**, `* rx|tx <t> <hex>` (in pieces `+<off>/<len>#<id>` beyond 64 bytes), as under `LOG ON`. It becomes
  the **reference** of its direction (`rx` or `tx`) and of its **type** (the first byte of its message, byte 5 of the frame
  counting from 0). The sequence **step** of a reference written whole is 0;
- **in diff form**, `* rx|tx <t> ~<tt>[ s<hh>][ <o>=<hex>]…` (`<tt>`, `<hh>` in hex, `<o>` in decimal). The frame has the direction
  of the line, the type `<tt>`, the class, the length and the bytes of the reference of this direction and this type, except:
  - its sequence number: `<hh>` if `s<hh>` is given, and the step becomes `<hh>` minus the reference's number, modulo
    256; otherwise the reference's number plus the step, modulo 256;
  - each `<o>=<hex>` replaces, starting at **offset** `<o>`, counted in the message after the type byte (byte
    `6 + <o>` of the frame counting from 0: offset 60 of the `0x05` is byte 66), the bytes `<hex>`, two digits per
    byte, without space. Only the bytes that changed are there, in runs of consecutive bytes;
  - the length and the checksum are recomputed (sum of bytes 1 to length − 4 of the frame, on 16 bits, low byte
    first; `55` at the end).

  `~<tt>` alone: the frame is identical to the previous one of its type, apart from the number. The reconstructed frame becomes the
  reference, with its step.

The type of a frame is that of its first message: the `0x04` alone and the `0x04` followed by a `0x1D` are the same type `04`,
but their length differs. The board writes whole every frame whose class or length is not that of the reference,
the first of each type after `LOG ALL`, after a lost or silenced line, after a `0x0A` (the layout of the `0x05` and of the
`0x06` changes) and every frame whose diff would not fit on one line. A decoder has none of this to track: a
whole line is always a reference. The frames written in diff form are today those of the loop (`0x03`,
`0x04` emitted; `0x02`, `0x05`, `0x06` received); a decoder does not depend on it.

`* lost <n>` (under `LOG ALL`): `<n>` log lines lost at this point (the ring buffer full, a failed write
to the USB; counted in `dropped` of `DEBUG`). The decoder forgets all its references there: a diff without a reference is
a frame of which it knows only the direction, the type and the instant, until the next whole line of its type, which the board
writes at the next frame of that type once the loss is noticed.
Under `LOG ON`, `* lost <n>` reports only a line in pieces (`+<off>/<len>#<id>`) that the full ring buffer took only in
part: `<n>` its lost pieces (counted in `dropped`), reported before the next piece that fits, or if there are none left,
before the next line that fits. A line lost whole, in pieces or not, is not reported there (only counted).

An excerpt (the `0x03` of the loop of the Sony FE 24-105 G), each line followed, here only, by what it says:

```
* tx 70000 F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55
* tx 70017 ~03 s12          identical, number 12: the step becomes 2
* tx 70034 ~03              identical, number 14
* tx 70051 ~03 11=10        offset 11 (byte 17 of the frame) is 10, number 16
* tx 70068 ~03 11=0005      offsets 11 and 12 are 00 and 05, number 18
```

The throughput, measured in the simulator over one minute at 60 Hz from power-up (`4_Firmware/sim/test/test_session135.c: t_log_all_minute`, the fake 135: its init, three gotos, the ring turned for 20 s; `test_std.c:log_all_minute`, the fake Tamron
F051): about 3.7 KB/s on average, 4.3 KB/s at worst over one second, less than 3 KB produced in 500 ms. The C3's USB
Serial/JTAG link is USB 2.0 full speed, CDC-ACM, in bulk packets of 64 bytes (ESP32-C3 technical reference
manual, chapter "USB Serial/JTAG Controller"); at the floor of one packet per 1 ms USB
frame, 64,000 bytes per second (the USB 2.0 standard, § 5.8.4, allows up to 19 per frame in bulk). These sources
are quoted from memory, without rereading: the throughput of the link on the board is not measured.

### 3.1 `CUSTOM` — the Custom switch of the Samyang AF 135

The Samyang AF 135 F1.8 FE has a two-position switch, **M1** (top) and **M2** (bottom). What each position does is
a configuration stored in **its flash**: `0` aperture (APERTURE), `1` AF, `2` MF. From the factory, `0x10`: M1 = AF, M2 =
APERTURE. The board presents itself as a modern body (`0x08` at `0x06`, § 2, "The ring"): the lens applies this
configuration. `CUSTOM` makes it possible to choose it without Samyang's tool (Lens Station). The tool `5_App/tool_station/` serves it.

- `CUSTOM READ`: reads it. The board emits `0x40 'P' 0xFA`, data byte `0x00` (19 bytes, class 2).
- `CUSTOM WRITE <h><b>`: writes it. `h` (M1) and `b` (M2), one digit each, `0`, `1` or `2` (`CUSTOM WRITE 10`: the factory
  setting). The board emits `0x40 'P' 0x38`, data byte `0x30 + (h << 4 | b)` (`WRITE 21`: `0x51`). The lens stores the
  value in flash and also sets it in RAM (`7_Docs/E-Mount/samyang.md` § 6.3).
- **M1 = high nibble**: the static analysis of firmware 1.06 links the high nibble to the top position of the switch
  (`7_Docs/E-Mount/samyang.md` § 5.1, § 5.2); the lens's traces name this position "top = M1"
  (`4_Firmware/traces`, astro-normal:35-37), and the factory `0x10` gives M1 = AF, M2 = APERTURE, Samyang's factory setting. Not checked on the lens: the first trial
  confirms it (`5_App/tool_station/`, `--man`).
- Case-insensitive words (`CUSTOM read`); any other text after `CUSTOM`: `er range CUSTOM READ|WRITE <0-2><0-2>`.
- **Response**: `ok` followed by the 16 data bytes of the lens's response, in uppercase hexadecimal, separated by a
  space, as it returned them. On reading, **the configuration is the 8th** (offset 9 of the `0x40` message;
  `ok 00 00 00 00 00 00 00 10 …`: `0x10`): its high nibble is M1, its low nibble M2. On writing, the lens returns
  the echo, 16 zero bytes, whether it stored the value or not (a value outside `0`-`2` is never emitted): only a read afterwards tells what is stored.
- The response **waits for the lens** (it answers at least 50 ms later; 1 s at most, then `er link timeout`): no other line
  is served meanwhile (one response per line). A `0x40` frame that is not the response — a notification from the
  135 (`'W'`, `'H'`, `'L'`), the response to another subcommand — does not end it: the board still waits for
  its own (§ 6). Failures: `er link timeout` (no response; `CUSTOM` is then refused, below), `er link framing`
  (the response, to the `'P'` command and the subcommand emitted, too short for its 16 data bytes),
  `er link aborted` (the lens removed, or the session left, during the wait), `er link bus` (the emission failed: nothing
  left; or the frame written without the board seeing the end of its sending, and it may have left: the lens may have
  executed it — `CUSTOM WRITE`, storing the value in flash — and answered it),
  `er refused` (refused by `bench_core`: never for a well-formed command), `er link desync` (below).
- **After `er link timeout`, `CUSTOM` is refused**: `er link desync`, nothing is emitted. Likewise after an `er link bus`
  whose frame may have left (the board does not say so otherwise: the next `CUSTOM` is refused `er link desync`; after
  an `er link bus` that emitted nothing, it is served), and after an `er link aborted`
  returned by a telemetry loss (`recovering`), the lens not removed, the command already emitted. The expected response
  may still arrive, as late as nothing bounds, and two reads are the same message: it would pass for the
  response to the next one (§ 6). The refusal holds until the lens's power supplies are cut, the lens then no longer
  having a response pending: **unplug then replug the lens**, `p0` then `p1`, `b` in `fault`, or the
  restart of the board. With the supplies established, nothing lifts it: neither a resume (`recovering`), nor `b` outside
  `fault`, nor `p1` in `fault`. The board emits nothing to resynchronise (by design). After an `er link bus` on
  `CUSTOM WRITE`, the value may have been stored: only a read, once the refusal is lifted, tells what is.
- **Conditions**: the board in `ready` (otherwise `er nolens`, `er busy boot`, `er fault`, the state table of `j`), the lens
  recognised as a Samyang **and** with LensType2 `8` (the 135; otherwise `er nocap custom`, nothing emitted); no command in flight (`er busy`).
  During the wait, a movement command (the barrel button included) is refused, `q` goes through.
- **Effects**: writing stores one configuration byte in flash (`7_Docs/E-Mount/samyang.md` § 7.2); the
  read has only effects in RAM, which the lens forgets at its power-up ("JIG" branch, `samyang.md` § 6.3).
  After either one, **unplug then replug the lens**: it starts again from its flash (`samyang.md` § 5.2), without
  the flags the read left in RAM, and the board redoes its init with it.
- **After a resume without cutting the lens** (a link loss, `boot_state=recovering`, then a new init, the lens still powered), the
  Samyang AF 135 returns to **M1 in AF and M2 in MF**, whatever its configuration (an accepted limit:
  the board does not correct for it). Its configuration comes back by **cutting its power** (unplug then replug
  the lens), or by rewriting it with **`CUSTOM WRITE`**, which also writes its flash.
- **The risk**: the format is established by the static analysis of the lens's firmware **1.06** (`7_Docs/E-Mount/samyang.md`
  § 7.4); on another version, it is not checked, and the board does not read the version: the operation is done at the
  user's own risk.

**The `bench_core` exception** (rule 7): in addition to its list for channel `0x40` (`'V'` 00, `'F'` FA/FB/32, `'M'` 00/31, for
a recognised Samyang), it lets through, **only for the 135 the session declares to it** (recognised Samyang, LensType2 8),
`'P'` `0x38` with a data byte `0x30 + (h << 4 | b)`, `h` and `b` from `0` to `2` (nine values), and `'P'` `0xFA` with a
data byte other than `0x53` (`0x53` sets the MTF flag, which changes the response to `'F'` FB). Any other `'P'` is
refused (`0x11` and `0x31`-`0x37` also write the flash), and these two towards any other lens, another Samyang included:
the same command writes their memory with semantics nobody has reviewed.

### 3.2 `CAPTURE` — recording a lens

To trace a lens without losing anything. The live log (`LOG`) goes through the 8 KB ring buffer and through the USB, loses
lines when the ring buffer is full, and caps the lines other than frames at 30 per second: the recording goes
through none of the three. The board stores in RAM what `LOG ALL` would write, then the host dumps it when it asks.
The live log does not change: `LOG` writes what it wrote, recording or not, and the recording does not depend on `LOG`.

- `CAPTURE START`: forgets the previous recording and starts one. Response: `ok size=<n>`, `<n>` the capacity of the
  buffer in bytes (`114688` on board v1.0). Refusal: `er busy capture` (a recording in progress; it continues).
- `CAPTURE STOP`: stops it. Response: `ok lines=<n> bytes=<b>`, its lines and its bytes (each line and its end of
  line). Refusals: `er range full` (it has already stopped on its own, the buffer full, below), `er range stopped` (already
  stopped by `CAPTURE STOP`), `er range empty` (no recording since the board's start-up). A refusal changes
  nothing in what is recorded.
- `CAPTURE DUMP`: dumps it (below), as many times as wanted, until the next `CAPTURE START`. Refusals:
  `er busy capture` (in progress: `CAPTURE STOP` first), `er range empty` (no recording since the board's
  start-up).
- Case-insensitive words (`CAPTURE start`); any other text after `CAPTURE`: `er range CAPTURE START|STOP|DUMP`.
  In any state, lens or not. Nothing is sent to the lens, nothing is written to flash (by design: the
  RAM, no flash); the recording is lost when the board restarts.

**What is recorded.** While it runs, the lines `LOG ALL` would write for the same activity, in the same
order, in the same format (§ 3: the `*` lines; "`LOG ALL`": the frames, whole or in diff form), whether a `LOG` is active
or not, and which one. With these differences, and only these:

- no cap: neither the 30 lines per second, nor the transition count; no line is silenced, and `* rxflood`
  is never in it;
- no loss as long as the line fits (below): neither ring buffer, nor USB; `* lost` is never in it;
- its diff-form references are its own: the first frame of each direction and of each type after
  `CAPTURE START` is whole, then everything happens as under `LOG ALL` (a frame of another class or of another
  length, or that follows a `0x0A`, is whole; a diff that would not fit on one line too); neither `LOG ON|ALL|OFF` nor the losses of the live log change anything there;
- the number `#<id>` of the pieces is its own, counted from 1 at each `CAPTURE START`.

During the recording, the board writes nothing more on the USB than what the commands and the already active `LOG`
ask for (rule 3). A recording started without a lens contains the complete sequence of the lens mounted afterwards:
`* xdetect … present`, the start-up (`* session`), the handshake, each frame of the init and its resends, up to
`ready` and the loop.

**The buffer full.** A line that no longer fits stops the recording: it does not enter, nor does any other afterwards;
a frame in pieces is in it whole or absent. `CAPTURE STOP` then returns `er range full`, and the head of the dump says
`full=1`.

**The dump.** `CAPTURE DUMP` is the only command that answers more than one line (§ 1, rule 1):

```
ok capture lines=<n> bytes=<b> full=0|1
<the n recorded lines>
capture end lines=<n>
```

- the head is the response: `<n>` the lines, `<b>` the bytes of the recorded lines (each one and its end of line), `full=1`
  if the recording stopped full, `0` otherwise;
- then the `<n>` lines, as recorded, each starting with `* ` and ended by `\n` (`\r` never);
- then the end, `capture end lines=<n>`, the same `<n>`.

Nothing is interleaved between the head and the end: neither a response (a line sent during the dump waits for its end, then
is served, in order), nor a log line (a live-log line produced during it is lost, counted in
`dropped` of `DEBUG` and reported by `* lost` under `LOG ALL`, like any failed write to the USB). The dump waits for its
reader: the board writes the rest only when the USB accepts it, without losing anything, whatever the reading pace;
a reader that no longer reads suspends it, and the board serves no other line before it has finished. A reader recognises
the start by the head, `ok capture `, in response to its command, and the end by `capture end lines=<n>`, after exactly `<n>`
lines: no recorded line starts like either of them.

**Reading a bundle.** One line at a time, from top to bottom, with the rules of "`LOG ALL`" (§ 3): a whole line (a
frame, or its pieces `+<off>/<len>#<id>` reassembled) is the reference of its direction and of its type; a `~<tt>` line is
reconstructed against it; a bundle has no `* lost`, so no reference is lost in it. `<t>` is the instant in
milliseconds since the board's start-up; the other lines have their form from § 3. The bytes of a frame are
counted as everywhere in this document (§ 2, the offset after the type byte).

**The capacity.** 114688 bytes (112 KB) on board v1.0, in static RAM: the buffer is reserved when the
firmware is built, never taken from the heap, and can neither run short there nor fragment it. What it holds: at the `LOG ALL` throughput measured in the
simulator (§ 3, "`LOG ALL`": 3.7 KB/s on average, 4.3 KB/s at worst over one second), from 26 to 31 s; at 5 KB/s, the
idle throughput of the published trace of the Sony FE 24-105 G (`7_Docs/E-Mount/traces/sony.txt`), about 22 s; less when one turns
a ring. A stage of 10 to 20 s fits in it; a longer stage stops full, and says so. The room it leaves to the
heap, in the board's ESP-IDF build (`idf.py size`, 2026-10-29): 321296 bytes of DRAM, of which 89608 taken by the firmware
without the buffer, 231688 free without it, 117000 with it. What the firmware then takes from the heap, counted in its code
and not measured: the stacks of its tasks (about 30 KB: the session 6144 bytes, the lens reception 4096, the
USB reading 4096, the log 3072, the store 3072, the sensor 2048, and those of ESP-IDF), the reception event
queue (32 events, about 9 KB), the buffers of the USB (9 KB) and of the UART (about 6 KB), the NVS and the rest
(a few KB), about 61 KB in all: there would remain on the order of 56 KB free, as much as everything the firmware
already takes. 128 KB would leave only about 40, 96 KB about 72, for a stage of 19 s at most at 5 KB/s. These are
estimates: `heap_free` and `heap_min` of `DEBUG` measure it on the board.

## 4. Moonlite — fallback

`:GP#` → 4-digit hex position + `#` · `:GN#` → target · `:SN xxxx#` → stores the target ·
`:FG#` → goes to the target · `:FQ#` → stop · `:GI#` → `01#`/`00#` · `:GV#` → `10` · `:GT#` → the temperature (below)
· `:GC#` `:GD#` `:GH#` → `00#` `02#` `00#` · `:SD#` `:SH#` `:SF#` `:SC#` `:PO#` `:C#` `:+#` `:-#`
→ no response · `:SP#` → ignored · `:FQ#` = `q`. **Exact bytes, without end of line** (`4000#`, `10`), as the
driver reads them. Focus only, silent, no error (a refused command does not move, `:GI#` says
`00#`). `:GP#` returns the position when it is valid (`READY`, a `0x06` read, line `f`, its limits known or not);
otherwise, outside `READY` as in `READY` without it, the last valid position read, forgotten on removal of the lens
(`boot_state=off`) or when another lens identifies, `0000#` without one. `:GN#` without `:SN` returns what `:GP#` returns; the
target of `:SN` lives as long as the board. `:GI#` answers like `e` (`01#` for `y`); `:FG#` goes through
the admission of `f<n>` (limits of `r`, move in progress), a refusal answers nothing; `:FQ#` is `q`.
`:GT#` returns the temperature of the board's sensor (`z`, § 2) in half-degrees, rounded to nearest, in signed hexadecimal
on 16 bits, 4 uppercase digits and `#`: 21.37 °C → `002B#`, -23.12 °C → `FFD2#` (-46), -0.50 °C → `FFFF#`.
**`0000#` as long as it is unknown** (`z` returns `-`), because Moonlite has no form for "unknown" (the author's
decision): a Moonlite client then reads 0 °C, as for a true temperature from -0.24 to 0.24 °C, which it does not tell apart.
The format is the one libindi's `moonlite` driver reads, the reference: `drivers/focuser/moonlite.cpp`,
`readTemperature`, which sends `:C#` (no response here, above) then `:GT#`, reads the response with `%X`, takes it as an
`int16_t` and divides it by 2 (read on `indilib/indi`, commit `0c7a3a2da4bc5e891a51cf98819bf77bf07fcbac`, on 2026-10-11).

## 5. `t` — the state of the board

One line, `key=value` separated by a space, these nine keys in this order, in any state:

`ext=1 present=0|1 boot_state=<state> busy=boot|- power_off=0|1 last_op=<op>:<ok|er>[:"<reason>"] mf=0|1|- oss=0|1|- ring=focus|ap|-`

The state of the board, and nothing else: nothing another letter already returns, no counter, no diagnostics (`DEBUG`, § 3).

- `ext`: the set of letters the board serves beyond the Pinefeat subset (`f r e a d s c`, and `v`): `1`, those of this
  document. At the head of the line. What a lens does not serve, its letter says (`er nocap …`).
- `present`: `0` without a lens (`boot_state=off`), `1` otherwise.
- `boot_state`: the state of the session, `off`, `powering`, `identifying`, `homing`, `restoring`, `ready`, `recovering`,
  `fault` (§ 7).
- `busy`: the sequence in progress, with the token of `er busy`: `boot` from `powering` to `restoring` and in `recovering`, `-` otherwise.
- `power_off`: `1` as long as `p0` holds the lens's power cut (no start-up before `p1` or `b`), `0` otherwise.
- `last_op`: the result of the last start-up, `-:ok` before the first, `boot:ok` on arrival in `ready`, `boot:er:"<token>"`
  on arrival in `fault` (the token of the reason: `lost`, `home_failed`…).
- `mf`: the lens's AF/MF switch, offset 62 of the `0x05`, bits 0-1: `1` MF (`03`), `0` AF (`01`;
  the Sony's AF/MF switch, the Samyang's Custom, M1 = `01`), `-` not published by the last `0x05` read (or the stream of
  `0x05` stopped, § 7), or neither `01` nor `03`.
- `oss`: the optical stabiliser, offset 64 of the `0x05`, bit 4: `1` on, `0` off, `-` not published by the last
  `0x05` read (or the stream of `0x05` stopped, § 7).
- `ring`: the role of the ring, the one the session holds, according to
  the switch (offset 62 of the `0x05`, bit 1: set, focus; otherwise aperture, § 2, "The ring"): `focus`, `ap`
  (aperture), `-` as long as offset 62 is not published. It is not recomputed from `mf`, which only tells `01` and `03`.

## 6. Transactions and late responses

The E protocol carries no request identifier: the late response to a request X is
indistinguishable from the response to the next request X. A request is a transaction: only one in flight, with a
deadline; it ends with its response, with its deadline, or with its failed emission. A failed emission after
the frame was written (the board did not see the end of its sending) may have left: the lens may have answered it, and its response
arrive afterwards, with no requester. Its response is the first frame
received whose first message is of the requested type and, for three types, whose content is that of the response to this request,
whatever the lens: `0x40`, the same main command and the same subcommand; `0x0B`, the exact echo; `0x0A`,
no bit nor any byte outside the request (its echo, or the request masked by the lens). Another frame of this type
(a `0x40` notification, the late response to a different request) does not end it: the request still waits for
its own. A reception error (§ 3, `* rx <t> err=…`) costs only the frame it hits: the request still waits
for its response until its deadline. No quarantine, since no bound on the lateness of a response is established: the
late response to a request identical to the one in progress (two `CUSTOM` reads, two `0x01`) cannot be told apart, and
ends it; this is why `CUSTOM` is refused after its deadline, and after its failed emission when the frame may have
left (§ 3.1). The session boundary: any request
emitted replaces the wait for the previous one; the outcome of an init request is read only during the init, which begins
with its `0x01`; with the lines idle, the reception is neither listened to nor kept. A session that begins after a cut
of the power supplies therefore receives nothing from the previous one. A resume (`recovering`, § 7) keeps the power supplies: a
delayed response from the session before (`10 00`, a `0x40`) may arrive in it and end a request of its type (accepted
as a limit, left for later). Nothing leaves between the `0x03` and the `0x04` of the loop: a request asked for in
the interval leaves right behind the `0x04`, its deadline counted from there. The resends of a one-off message: § 3
(`* resend`).
The loop: at each VD edge, the `0x03` at VD + 8.6 ms and the `0x04` at VD + 10.1 ms, each served in its window of
2 ms (`PAIR_WINDOW_US`, `components/txn/txn.c`): the frame is emitted only if the board's step that serves it began
at most 2 ms after its deadline. The window is judged at the start of this step, not at the emission: the instant the frame leaves
is not bounded, the time the step spent before it not being counted. A frame whose step begins outside its
window (the board held up, a flash write) is discarded with its pair, without catching up, and counted (`pair_late`,
`DEBUG`): the `0x03` discarded, no `0x04`; the `0x04` discarded, the `0x03` left alone, and what was waiting for the `0x04` leaves in
its place. Each edge starts again from zero: of the edges passed when the step begins, only the most recent one is served. The `0x1D`
of a move, hooked to the `0x04`, leaves with the first pair that leaves: an absolute position, resent as is
at the following pair, never replaced by a stop. What is emitted is emitted in the order in which the board accepted it: a
move accepted between the `0x03` and the `0x04` while a message is already waiting there for this `0x04` (a request) does not leave
in this `0x04`, in front of it, but with the following pair, behind it: nothing changes for the host but this delay of one
VD frame. A move accepted after a stop (the `0x1C` of a `q` or of the stall, held or not) waits for the end of this
stop (§ 3); a stop never leaves behind a move accepted after it. A `0x04` that carried it and whose emission failed may have left
anyway, and the lens received it twice: as after a resend (§ 3), an acknowledgement `1D 00` received before the
lens has started does not count as arrival; arrival is then judged on the position, equal to the target, and on
rest, otherwise it is the resend, then the stall.
On the app side: after a timeout, `v` then 100 ms of silence before the next command (the board
answers in order: a late response is past when the response to `v` arrives).

## 7. Start-up (without command)

The board starts the lens **as soon as it appears**: insertion confirmed by the presence contact D2 (XDETECT, § 3),
without command; not after `p0`, as long as `p1` or `b` has not been issued. Fixed sequence: logic rail, motor rail, VD,
handshake, `0x01`, then the init: `0x07`, `0x3F`, `0x08`, `0x0B`, `0x09`, `0x0D`, `0x10` (the homing), `0x0A`, and the
loop; a `0x01` without response has three attempts, then a soft reset (a `0x0A`), once per session, and the init starts again.
A response too short for what the board reads of it is treated as the absence of response of its step: a `0x07` of
less than 4 bytes (the identity) and a `0x08` of less than 6 (the range) are resent, then tolerated without them; a `0x10` without
its result byte (less than 2 bytes) stops the init as without response, and counts a failure for the pilot's homing.
The byte of the `0x08` that enters the mark key is read from 3 bytes on; an empty response to the `0x3F` is not truncated.
A `0x08` that answers no request of the init is not read: in session, it changes neither the mark key nor the range of `a` (a lens that republishes its range is ignored: the range read at the init stays valid).
**The limits are neither measured nor stored**: they are those the lens publishes in its `0x06` (line `r`), and
they apply to every goto (`f<n>`, `m<n>`, `jg`, the button, `:FG#`): `er range limits`; unknown (line `r`),
no goto is admitted. A failure (lens silent
after the soft reset, no `0x05`, link loss) is counted: `recovering`, then a new attempt 3 s later, without
cutting the rails; at the fourth consecutive one, `fault` (`last_op=boot:er:"lost"`). The loss is that of both streams, `0x05`
and `0x06`, 2 s without either in `ready` or during the return that ends a start-up; only one of the two stopped for 2 s, the other
running, is not a loss: what it carries becomes unknown, as if never received, until its next message — for the
`0x06`, the position and the limits (`f`, `r`, `f<n>`, `f±n`, `js`); for the `0x05`, the aperture read back (`o`), the movement
byte, offsets 62 and 64 (`mf`, `oss` of `t`) and the mark (`j` returns `-`, read back on its return). The role of the
ring (`ring`) and the aperture it publishes remain the last ones: on the return of the `0x05`, an aperture published by the
ring different from the last one is a change, taken as setpoint; offset 66 is logged again only if it has
changed. In `fault`, a
stopped stream follows the same rule, 2 s after its last message or after the entry into `fault` if that is later: the same
fields become unknown until its next message. Both stopped are not a loss there: the session stays in `fault`, `last_op`
unchanged, without sending anything for it or counting a failure; it leaves `fault` only by `b`, `p0`, `p1` or the removal of
the lens. A `0x05` or a
`0x06` too short to be read (less than 29 and 12 bytes respectively) does not count as received.

`boot_state` (line `t`) follows the session: `off`, `powering`, `identifying`, `homing` (the pilot's homing,
only if the init stopped before its `0x0A`), `restoring`, `ready`, `recovering`, `fault`. From
`powering` to `restoring` and in `recovering`, the letters that need the lens answer `er busy boot`, `r`
included, `e` answers `y`; `q` answers `ok` there (in `homing`, and in `identifying` from the `0x10` of the init to its response or its deadline: `er busy home`). **Return at the end
of start-up**: at the end of each start-up, the board returns on its own (`restoring`) to a target, the last position
after a resume, the mark otherwise (the author's decision of 2026-10-22: a resume disturbs as little as possible; the mark
is a convenience for getting started). A **resume** is the start-up that follows a loss (`recovering`), or the first one
after a restart of the board by a panic or by a watchdog (`DEBUG`: `reset=panic`, `task_wdt`, `int_wdt`,
`wdt`). The **last position** is that of `ready`: the target of the move that was in flight (`f<n>`, `f±n`,
`m<n>`, `jg`, `:FG#`, the short press of the button), otherwise the last position read in the `0x06` (whether a move, the ring or the
button set it; a stopped `0x06` does not erase the last one); it holds only for the same lens at the same
nominal focal length (the mark key, line `j`): another lens, another focal length, or no known position, and it is
the mark. Every other start-up goes to the mark, whatever the previous position: the board's power-up
(and any other restart cause: `poweron`, `brownout`, `usb`…), the lens plugged in, `b`, `p1` (where it starts, § 2). The last
position is never written to NVS: the board keeps it in RTC memory, which survives a restart without power-up;
at power-up, what remains in this memory is erased without being read, and when read back after a restart,
it must carry its checksum (a write interrupted by the restart does not read back: the mark). The lens
removed (XDETECT), `p0`, `b` and `p1` in `fault` erase it; `p1` elsewhere is without effect (§ 2). **The mark**: the board reads the one for this lens and this focal length
(line `j`) — 500 ms at most, failing which there is none; the resume towards the last position likewise waits for this
read. **The approach**, the same towards either target, within the limits of `r`: the board arrives from the side of the target's
direction — stored with the mark; for the last position, that of the move in flight (from its start position to its
target), otherwise that of the last position change read (unknown: decreasing); if the direct path would arrive from
the other side, it first aims at the target ± X, clamped to `r`, then the target; X = 200 steps on the Samyang AF 135
(LensType2 8), otherwise 1 % of the travel of `r`, at least 1. Already on the target, it goes straight there only if the last
move read (`0x06`) in the session was in the direction of arrival; otherwise, or with no move read (the homing of
the init included), via the target ± X, as from the other side: the mechanical backlash is taken up. The return ends in `ready`:
arrived on the target, stopped by `q` (the `0x1C`), stalled, or abandoned as by `q` (the `0x1C`) when another nominal
focal length (`0x05`, the mark key) or other limits (`0x06`) are read during it, without aiming at the mark of the new
focal length — a stopped stream, which makes them unknown, is not a change of them; a loss during it is a counted
failure, as during the homing, and the board resumes, towards the same target. Without a target, or a target outside the limits: `ready`
without movement (a last position outside the limits does not fall back to the mark). Nothing is written to the NVS;
`jg` and the short press of the button go to the mark as they are, without this approach. Log: `* restore` (§ 3).
