# INDI driver `pinefeat_cef` — upstream, its fixes, the Basilisk extension

[Français](README.fr.md)

**Date** : 2026-09-24
**Dernière révision** : 2026-10-23
**Statut** : active — upstream `1dd9b34f24df6fd74ed45be17823fc937e192b47`, then `patches/fixes`, then `patches/basilisk`
**Référencé par** : `README.md` (§ Software), `7_Docs/MANUAL.md`, `CLAUDE.md` (§ Gotchas), `6_Driver/indi/UPSTREAM.md`,
`6_Driver/indi/CMakeLists.txt`, `6_Driver/indi/test.sh`, job `indi` of `.gitea/workflows/ci.yml`

The driver in this directory is INDI's Pinefeat focuser, `pinefeat_cef`, taken from `indilib/indi`, extended with two
patch series, each of which can be proposed as it is to indilib as a separate pull request:

1. **`patches/fixes/`, the fixes**: eight defects of upstream, one patch per defect, and the driver version bumped
   to 1.2; they hold for any controller;
2. **`patches/basilisk/`, the Basilisk extension**: one patch, on top, that adds our board's set, defined only for a
   board that announces it (`ext=1`); it does not change the version, 1.2 (by design).

There is no third layer: `pinefeat_cef.h` and `pinefeat_cef.cpp` are exactly upstream, then the fixes, then the
extension, and the CI checks it at every run (§ "What the CI demonstrates"). By the author's decision (2026-10-19), the
driver keeps upstream's name, identity and numbering: the binary `indi_pinefeat_cef_focus`, the device "Pinefeat EF
Lens Controller", the `setVersion` version bumped as indilib does it: 1.2 by the fixes, assuming indilib accepts them;
the extension does not bump it (the author's decision, 2026-10-20). It has no version guard: a board connects whatever
its version. Nothing is submitted to indilib: the author will contact Pinefeat before opening the two pull requests,
whose descriptions are ready in `patches/fixes/PULL_REQUEST.md` and `patches/basilisk/PULL_REQUEST.md`.

## Upstream

`drivers/focuser/pinefeat_cef.{h,cpp}` of `indilib/indi` at commit `1dd9b34f24df6fd74ed45be17823fc937e192b47`,
v2.2.5 (driver 1.1), identical to indilib's `master` on 2026-10-19. Their git blob identifiers, which `test.sh`
checks: `8ba29fef695e36f8c2267e27fbfea8a28556e03b` (`.cpp`), `4d99784cafa6f8375a65a096b11f42e1dc200449` (`.h`).
Its defects, those the series fixes and those that remain, are in [`UPSTREAM.md`](UPSTREAM.md).

## The fixes — `patches/fixes/`

A fix changes only what the defect it names describes, towards the behaviour upstream intended; any other visible
change is extension (the author's decision). The `UPSTREAM.md` entry of each one states the defect, and why
it is a fix.

| Patch | Defect fixed (`UPSTREAM.md`) |
|---|---|
| `0001` | the reply returned as read: no terminating zero at 15 characters, its line end in the texts shown and the log, `nc` compared by `strcmp(…) > 0` (L09-05) |
| `0002` | `%d` for the moves, which are `uint32_t` values (L09-08) |
| `0003` | the aperture shown without a decimal (L09-07) |
| `0004` | the state refreshed at every pass of the timer, 50 ms, instead of once a second (L09-09) |
| `0005` | a `Busy` of a move or of `CALIBRATE` that never ends when the state can no longer be read |
| `0006` | the same position error in the log at each refresh, for as long as the lens is missing |
| `0007` | the reply bounded in bytes and not in time: `CEF_TIMEOUT` waited for each byte, a trickle without a line end holds the driver for tens of seconds; now a single deadline, `CEF_TIMEOUT` after the command is sent, for the whole reply |
| `0008` | the rest of a stale line taken for the next reply (L09-04, in part), read within the deadline of `0007` |
| `0009` | the driver version, 1.2 |

Against a Pinefeat adapter, without `ext=1`, the driver in this directory is upstream with these differences only.

## The extension — `patches/basilisk/`

Our board serves the Pinefeat protocol on `v f r e a d s c` (`7_Docs/PROTOCOL.md`), and the original driver drives it
as it is. The extension adds what the board serves beyond that. **It is optional**: nothing observable changes for a
Pinefeat (by design), focusing works without it.

**The set exists only if `t` carries `ext=1`.** After `v`, the driver sends `t`. If the line carries the token `ext=1`
(compared whole), the set is defined; otherwise (`er` from a Pinefeat adapter, no reply, no token), no property of the
set, none of its letters, is sent, not even if a client writes one of its properties by name.

| Function | Letters | Property | Note |
|---|---|---|---|
| aperture read back | `o` | `APERTURE` (`FNUMBER`, read-only) | read again every second when still: follows the lens's ring; `Idle` if the lens does not serve an aperture |
| stop | `q` | `FOCUS_ABORT_MOTION` | the standard "abort" capability (`FOCUSER_CAN_ABORT`), set at connection |
| mark | `j` `js` `jg` `jx` | `FOCUS_MARK` (`MARK`, read-only); `FOCUS_MARK_CTL` (`MARK_SET`, `MARK_GOTO`, `MARK_CLEAR`) | stored in the board; read again every second when still (the barrel button changes it too) |
| status LED | `k` `k<n>` | `LED_BRIGHTNESS` (`LEVEL`, 0 to 100 %, Options tab) | the board does not keep it: stored in the INDI config and sent again at each connection; the value shown is the one `k` reads back |
| end of a move | `g` | the absolute position (and the relative one, for a relative move) | read when `e` answers `n` after a move started by the driver (absolute, relative, `jg`), then during the stop window (below) |
| restart the lens | `b` | `LENS_REBOOT` (`REBOOT`) | the last resort |
| lens name | `i` | `LENS_INFO` (`LENS_NAME`, read-only, "Lens" tab) | read again every second when still |
| temperature, humidity, dew or frost point | `z` | `FOCUS_TEMPERATURE` (`TEMPERATURE`, °C); `FOCUS_HUMIDITY` (`HUMIDITY`, %RH); `FOCUS_DEW_POINT` (`DEW_POINT`, °C), read-only | read again every second, when still as when moving; **defined only for as long as the board knows them** (below) |
| bounds of the position | `r` | the range of the absolute position and of `FOCUS_MAX`; `CALIBRATE` | below |
| last restart of the board | `x` | `BOARD_RESTART` (`CAUSE`, read-only, Info tab) | the token of the cause; read at connection, then every second, when still as when moving; an abnormal restart is a warning in the log (below) |

**The end of a move is read through `g`**, never through `DEBUG` (the upper-case letters are not for a driver):

| `g` | state of the position |
|---|---|
| `ok` | `Ok` |
| `aborted` (the `q` of `FOCUS_ABORT_MOTION`, the only one that sends it: the barrel button sends none) | `Idle`, the state `INDI::Focuser` gives to a successful abort: a cancellation is not a failure |
| `stall`, `unconfirmed`, `-`, no reply | `Alert`, and the result in the driver's log |

A position that `f` does not read (`nc`, `er fault`) gives `Alert`, whatever `g` says. This state stays until the next
move: reading the position again when still does not set it back to `Ok`. After `stall` or `aborted`, the driver reads
`g` again at every pass of the timer for 5 s (`unconfirmed` arrives at most 4.5 s after the first sending of the
`0x1C`, `PROTOCOL.md` § 3): if it turns to `unconfirmed`, the position turns to `Alert` and the log says `Stop not confirmed: the motor state is unknown.`; if it changes otherwise, or at the end of the 5 s, the tracking stops. A move
started within the window stops it too. **Every `Busy` set by the set ends** when `e` answers `n`: a move through
`g`, `b` through `f` (`Ok` if it returns a position, `Alert` otherwise).

**The board's last restart is read through `x`**, never through `DEBUG`: `x` returns its cause and the time elapsed
since, in ms (`PROTOCOL.md`, line `x`). `BOARD_RESTART` carries the token of the cause, `Alert` for an abnormal cause,
`Ok` otherwise. The board can restart without the port closing (we do not know whether the C3's USB survives a panic),
and it then resumes its lens (`PROTOCOL.md` § 7): the focus moves. A restart is the first reply of the connection,
then a reply whose cause has changed or whose time is smaller than it can be without a restart (it starts again from 0
at each restart: two restarts of the same cause are told apart, even close together). Without a restart, the board's
time has grown since the previous reply by at least the host's time between the arrival of that reply and the sending
of the next command, whatever the delay of either: the board reads its clock after it has received the command and
before its reply arrives. The margin is 10 ms and 0.1 % of that time: the board truncates its time to the millisecond,
and its clock and the host's do not tick at exactly the same rate. `x` is read every second even while `e` answers
`y`, so that the warning arrives during the resumption, which the board performs with `e` at `y`, and not after it;
`z` too, so that a measurement the board no longer knows (stale after 3 s, `PROTOCOL.md`, line `z`) does not stay
published during a long move. The rest of the set is read when still only.

| Cause | Log, once per restart |
|---|---|
| `panic`, `int_wdt`, `task_wdt`, `wdt`, `brownout`, `unknown` | a warning that names it in plain words: `The board restarted: its firmware crashed (panic).` |
| `poweron`, `sw`, `usb` (opening the port can restart the board), `jtag` | nothing |

**The bounds of `r` are the range of the position.** Against our board, they are those the lens publishes
(`PROTOCOL.md`, line `r`): nothing is measured, there is nothing to calibrate (the author's decision). At
each successful read of `r` (the connection, then once a second when still), the driver sets the range of the absolute
position and that of `FOCUS_MAX` to `<min>..<max>`, and the value of `FOCUS_MAX` to `<max>`; it sends them to the
clients only if they have changed, and the log says so (`Lens focus range 13873-30738.`). A target outside the range is
refused by `INDI::Focuser` before it reaches the board. A read that fails changes nothing: the last known bounds
remain. Each connection starts again from upstream's range, 0 to 32767. **`CALIBRATE` returns these bounds**: it
reads `r` again and sets them, without `Busy`, without sending `c` (the board answers it `ok` without doing anything),
without moving anything; `Ok`, or `Alert` if `r` fails. Against a Pinefeat adapter, none of this: the bounds and
`CALIBRATE` are upstream's, because nobody here knows what its `r` returns before a calibration (`UPSTREAM.md`,
L09-03).

**The minor of `v` still decides whether `r` is read**: it is upstream's rule, which the extension does not bypass. Our
firmware answers `1.3` (the author's decision, for this rule), `r` is read. A board whose minor was below 3 would make this driver lose the bounds too,
extension included: the range would stay upstream's, and `CALIBRATE` would answer `Ok` without reading anything.

**An error is not a value.** In `FOCUS_MARK` and `LENS_INFO`, an `er …` reply leaves the field empty; the state is
`Alert` if the value exists but cannot be read for now (`er nolens`, `er busy boot`, `er fault`), `Idle` if the board
does not serve it (`er nocap`: no lens identity for the mark), `Ok` with a value.

**The temperature, the humidity and the dew point are never published unknown.** `FOCUS_TEMPERATURE` is the
conventional property that Ekos reads, to refocus on a temperature change and for Adaptive Focus; it takes any
published value as it is, without looking at the state of the property. `FOCUS_HUMIDITY` and `FOCUS_DEW_POINT` are
specific to this driver, only displayed. All three come from `z` (`21.37 48.02 9.91`): the temperature, the humidity,
then the condensation threshold that the board computes, the dew point if it is positive or zero, the frost point if it
is negative; the driver publishes it as it is, without computing or compensating anything. The board returns `-` alone
when it does not know the measurement, and the threshold `-` when it does not define it (`PROTOCOL.md` § 2). Each
property exists only for as long as the board returns its value: defined at the first one, updated afterwards,
**deleted** as soon as the board no longer returns it, does not answer, or answers something else; a client then sees
no number rather than an old number. The log says so (`Board temperature and humidity known.` / `… unknown: not published.`, `Board dew or frost point known.` / `…`).

### What a Pinefeat sees of it

Until `t` answers, the driver does not know whom it is talking to; the extension therefore has three effects on any
controller, and that is all a Pinefeat adapter sees of it:

- **`t`, once per connection.** A Pinefeat adapter answers it with `er` (`PROTOCOL.md` § 2; that is what tells it
  apart); if it answered nothing, the connection would wait 3 s longer and the log would report a read error.
- **A line that starts with `*` is never a reply**: the bench page can leave our board in `LOG ON`, which emits
  `* …` lines (`PROTOCOL.md` § 3). It is skipped up to its line end, whatever its length, and the reply is the next
  line, up to 3 s after the command (the deadline of `0007`, which nothing extends: a `*` line that does not end makes
  the command fail after 3 s). No Pinefeat reply starts with `*`.
- **At `v`, only a line in the form of a version is the reply** (`<maj>.<min>`, which upstream already reads as
  a version), read into a large buffer. Opening the port can restart our board, and the lines of its ROM
  (`ESP-ROM:…`, `SPIWP:0xee`…) arrive after `v` is sent: skipped up to the version or until 3 s after the command;
  upstream tries `v` three times. Without them, our board is back to the refused connection of audit R5. A Pinefeat
  adapter answers `v` with its version: it sees nothing of this. If it answered something else, it would no longer
  connect.

These last two are extension, not fixes: they fix no defect of upstream in front of a Pinefeat.

## Building, installing next to the package

```
sudo apt install cmake make g++ pkg-config libindi-dev     # libindi 2: the INDI PPA, ppa:mutlaqja/ppa
cmake -S 6_Driver/indi -B build && make -C build
sudo make -C build install
```

`bash 6_Driver/indi/build.sh`, from any directory, does the first two lines in `6_Driver/indi/build`, without
installing. The driver builds against libindi 2 only (2.2.5 in CI); against 1.9.9, `cmake` refuses it.

**The binary carries upstream's name, `indi_pinefeat_cef_focus`, which the `indi-bin` package also installs**, in
`/usr/bin`. `make install` installs ours under the `cmake` prefix, `/usr/local` by default: alongside, without
overwriting the package's, nor being overwritten by an update of the package. Do not pass
`-DCMAKE_INSTALL_PREFIX=/usr`: that would silently replace the package's file. `indiserver`, which Ekos launches, finds
a driver through the `PATH`, where `/usr/local/bin` comes before `/usr/bin` on an ordinary Ubuntu installation:
`command -v indi_pinefeat_cef_focus` tells which one will be taken. To go back to the package's driver,
`sudo rm /usr/local/bin/indi_pinefeat_cef_focus`. In Ekos, the driver is already declared by INDI (`drivers.xml`): in
the profile, Focuser → "Pinefeat CEF"; the device is named "Pinefeat EF Lens Controller" in the INDI panel; the board's
serial port, the baud rate has no effect (a USB port).

## What the CI demonstrates

The `indi` job of `.gitea/workflows/ci.yml` (Ubuntu 26.04, libindi-dev 2 from INDI's PPA) runs `build.sh`, then
`test.sh`, which, in `6_Driver/indi/build-test`:

1. **removes the two series** from the files of this directory, in reverse order, and checks that upstream's files
   remain (their blob identifiers); then **applies each series with `git am`** on the state that precedes it, and
   checks that upstream, then the fixes, then the extension yield the files of this directory, byte for byte;
2. checks that **the lines touched by each series follow indilib's style**: passed through `astyle` with the options
   of indilib's `README.md`, as its `scripts/check-codestyle.sh` does;
3. **compiles the three states**, upstream, upstream and the fixes, the driver, and plays them with
   [`test/test_driver.py`](test/test_driver.py): each binary started on its own, spoken to in INDI XML on its standard
   input and output, against a fake controller on a pty.
   - **Against a fake Pinefeat** (`v f r e a d s c`, `er` to any other letter), the three states. The version each one
     declares (`DRIVER_INFO`): 1.1 for upstream, 1.2 after the fixes, still 1.2 after the extension. The checks of
     upstream's behaviour (the connection at `v` = 1.3, 1.2, 0.9 and 2.0, `r` read according to the minor; the goto,
     the relative move, the speed, the aperture, the original `CALIBRATE`; no property of the set and none of its
     letters, even when written by their name; libindi 2 itself refuses a property that is not defined,
     before the driver, as for upstream) pass on all three: without `ext=1`, the extension shows only as one `t` per
     connection. One exception, pinned down by its own check: a reply to `v` that does not have the form `<maj>.<min>`
     (`abc`) is taken for the version by upstream and by the fixes, and the controller is not detected by the
     driver (§ "What a Pinefeat sees of it"). Each check of a fix passes on the fixes and on the driver,
     and fails on upstream **with the symptom it declares** (a fragment of its failure message: `'1.3\n'`,
     "lens is not attached" for `oops`, `%.f`, two `e` less than 0.1 s apart, the wait for `Alert` that expires, the
     error logged more than once, the error of an `e` that does not come within the bound under a trickle of one byte
     every 1.5 s, `e` followed by `e` after the stale line): a failure from another cause is a failure of the suite. Only the check of the 15-character reply is not played on upstream, whose reading beyond the buffer
     gives no certain symptom. The stale line is written after the last command of a refresh, and its rest arrives
     before the `e` of the next one: confusion with upstream's cadence (L09-09) is ruled out. **A stream
     without a line end** (32 bytes every 5 ms, without end) after an `e`, played on the three states: this command
     and the next two each fail, their `Serial read error` read at the latest 5 s after the fake controller received
     the command (`CEF_TIMEOUT`, and 2 s for the error to cross the pipe and the XML parser to the test); once the
     stream has stopped, the refreshes resume (`f` sent). Upstream passes it (it overflows `CEF_BUF` at once): it is the
     non-regression check of `0008`, whose reading of the rest of a stale line happens within the deadline of `0007`.
   - **Against a fake Basilisk** (`ext=1`), the driver: the connection through the restart (the ROM lines at the
     first `v`) and a `LOG ON` log in front of each reply, a line cut around a command; the set defined, `w` and `n`
     never sent; the bounds of `r` and `CALIBRATE`; the end of an absolute **and relative** move through `g` (`ok`,
     `stall`, `aborted` through `q`, then `unconfirmed`, on `ABS_FOCUS_POSITION` as on `REL_FOCUS_POSITION`); an end
     whose `f` can no longer be read, `Alert` despite `g` at `ok`, and a restart (`b`) after which `f` does not
     answer, `Alert`; the mark; the LED, set, saved in the INDI config and sent again (`k40`, read back) to a fresh
     board at the next connection; the restart; `o`, `i`, `z` and its unknown forms; `z` during a 10 s move (`e` at
     `y`): a new value published, then `-` which removes the properties, each less than 2 s after the board returns
     it, before the end of the move; the board's last restart (`x`): each of the ten causes in `BOARD_RESTART` at
     connection, the warning for the six abnormal ones, its text written by hand, and for them only, `BOARD_RESTART`
     read-only, `DEBUG` never sent; a reconnection to a board that has not restarted since the previous connection,
     still `panic`, its time grown: a warning at each connection; a connection of a few seconds without a restart,
     without a warning; then a restart with the port open, followed by a 4 s resumption (`e` at `y`): the warning in
     less than 3 s, during the resumption, only once; a second restart of the same cause, a second warning; two
     restarts of the same cause one second apart, `panic 300` then `panic 900` (the time has not gone back): one
     warning each; 30 s without a restart, the last cause `panic`, each reply delayed at random by up to 0.4 s: no
     warning after the one at connection; the lines the extension skips, without end (ROM lines at `v`, in a loop:
     each of the three `v` fails within the same 5 s bound and the board is not detected; a `* …` line that never ends
     after an `e`: the command and the next two fail within the bound, then the refreshes resume); then a Pinefeat on
     the same driver, without the set and on upstream's range.

   The checks wait for events (a command received, a state published), not for durations: a slow runner only makes
   them wait longer. When a check verifies an absence (no letter sent), it waits until the driver has processed
   everything before it: `FOCUS_SPEED` set and read back. The cadence is judged on the gap between two consecutive `e`
   (at least 0.9 s), which a load can only lengthen. The only exception is the bound itself: an error must arrive
   at most 5 s after its command, `CEF_TIMEOUT` and 2 s of margin, when the defects it shows hold the driver for tens
   of seconds or for ever.

What these fake controllers do is written in `test/test_driver.py`: the protocol of `PROTOCOL.md` for the board,
upstream's reading of its replies for the Pinefeat, invented durations (a move lasts 1 s). No Pinefeat adapter has
been connected to this driver; on hardware, nothing of the above is demonstrated by the CI. `test.sh` is not in
`## Test` of the `CLAUDE.md`: the relevance probe replays `## Test` in an image where libindi 2 does not exist.

## Redoing a series

The files of this directory and the patches change together, in the same commit, and `test.sh` refuses to let them
diverge. To change a fix or the extension: in a repository where `drivers/focuser/pinefeat_cef.{h,cpp}` are upstream's
(a clone of indilib at the named commit, or the `build-test/upstream` tree that `test.sh` leaves behind), `git am` the
two series, modify the commit you want (`git rebase -i`), then `git format-patch --zero-commit --no-signature` each
series into its directory, and copy the two driver files here. The message of each commit is the description of the
defect fixed; the `PULL_REQUEST.md` of each series is updated along with it.

## License

The driver is under the LGPL 2.1 or later, like the original file, whose header (Pinefeat LLP, then Jasem Mutlaq's
Moonlite) is kept; the extension adds its line to it (zUrp Astronomics, 2026). The files are modified by the patches of
`patches/`, dated in their header. The full text of the LGPL 2.1 is in [`LICENSE`](LICENSE), next to this file; it
covers `6_Driver/indi/`.
