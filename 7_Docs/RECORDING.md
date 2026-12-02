# The lens recording file

[Français](RECORDING.fr.md)

**Date** : 2026-10-29
**Dernière révision** : 2026-10-29
**Statut** : active — the format of the file that the bench page's "Record a lens" assistant downloads; the file names this document
**Référencé par** : `5_App/emount-bench.html` (`capPacket`, the file's `# format:` line), `5_App/test/test_app_vm.cjs`, `7_Docs/README.md`

This document is enough to read a packet without the page's code. The content of the recorded lines, for its part, is
that of `PROTOCOL.md` § 3.2 (`CAPTURE`), to which it refers.

## 1. What it is

The "Record a lens" assistant ("Enregistrer un objectif") of `5_App/emount-bench.html` traces a lens in
**steps**: each one is a recording by the board (`CAPTURE START`, then `CAPTURE STOP`), unloaded at once
(`CAPTURE DUMP`). The board holds only one at a time, 112 KB, about twenty seconds: hence the steps, each one
named by the user. The packet is **a single text file**, `emount-bench-recording-<date>.txt`, which
the user attaches to the repository's "new lens" issue (`.github/ISSUE_TEMPLATE/new-lens.yml`).

Nothing in it is filtered, masked or retouched: the lines of each step are those the board unloaded, in their
order (decision of the author of 2026-10-29: the trace is the user's). The page does not analyse them and does not
check the identity of the lens.

The file is in UTF-8 (the board's lines are in ASCII; a step name may not be), each line ended
by `\n`.

## 2. The shape

```
# emount-bench lens recording
# format: 7_Docs/RECORDING.md (https://github.com/zUrp-Astronomics/basilisk)
# date: 2026-10-29T21:31:00.123Z
# v: 1.3
# i: SAMYANG AF 135mm F1.8
# DEBUG: ok reset=poweron dropped=41 … heap_free=60100 heap_min=56900
# DEBUG at connection: ok reset=poweron dropped=3 … heap_free=61200 heap_min=57344
# steps: 2

=== step 1: start-up, lens mounted during the recording
# CAPTURE STOP: ok lines=812 bytes=40310
# CAPTURE DUMP: ok capture lines=812 bytes=40310 full=0
# received: lines=812 bytes=40310
* xdetect …
* tx … F0 …
…
# end: capture end lines=812

=== step 2: ring turned one way then the other
…
```

Three kinds of lines, recognised by their start:

- **`# `**: a line from the page, `# <key>: <value>`. The value is the board's reply as is, or
  `(no reply)` when the board did not reply.
- **`=== step`**: `=== step <k>: <name>` opens step `<k>` (from 1 to the number in `# steps:`); `<name>` is the text
  the user gave the step, free, up to the end of the line.
- **`* `**: a line recorded by the board. It belongs to the step opened above it.

An empty line carries nothing: it separates the header and the steps, for the eye.

No recorded line starts with `# ` or with `===` (`PROTOCOL.md` § 3.2: each one starts with `* `): the
split depends only on the first character of each line.

## 3. The header

| Line | What it says |
|---|---|
| `# emount-bench lens recording` | the first line of the file, always the same |
| `# format:` | this document, its path in the repository |
| `# date:` | the instant of the download, ISO 8601 in UTC, read from the computer's clock |
| `# v:` | the board's reply to `v`, read at connection: the version of its firmware (`PROTOCOL.md` § 2) |
| `# i:` | the board's reply to `i`, read at download, after the last step: the identity of the lens mounted at that moment (`PROTOCOL.md` § 2), or the board's refusal (`er nolens`, `er busy boot`…) |
| `# DEBUG:` | the board's reply to `DEBUG`, read at download: its diagnostic at the end of the packet (`PROTOCOL.md` § 3, line `DEBUG`: `dropped`, `pair_late`, `heap_free`, `heap_min`…) |
| `# DEBUG at connection:` | the board's reply to `DEBUG`, read at connection |
| `# steps:` | the number of steps that follow |

`v` and `DEBUG at connection` are those of the last connection before the download. If the lens changed between
two steps, or the board between two connections, the file does not say so: only the trace itself shows it (the
`0x07` of the identification, `* xdetect`, the instant `<t>` that goes back after a restart of the board).

## 4. A step

After its `=== step` line, in this order:

| Line | What it says |
|---|---|
| `# CAPTURE STOP:` | the board's reply to the first `CAPTURE STOP` of the step that got one: `ok lines=<n> bytes=<b>` stopped by the user; `er range full` stopped on its own before, the buffer full; `er range stopped` already stopped by an earlier `CAPTURE STOP` whose reply did not arrive (`PROTOCOL.md` § 3.2) |
| `# CAPTURE DUMP:` | the head of the unload, as received: `ok capture lines=<n> bytes=<b> full=0\|1` |
| `# received:` | what the page received between the head and the end: `lines=<n>` the lines, `bytes=<b>` their bytes, each one and its line ending counted |
| `* …` | the received lines, as is, in the order of the unload |
| `# end:` | the end of the unload, as received: `capture end lines=<n>` |

**A whole step**: `received` gives the same `lines` and `bytes` as the head, and `end` the same `lines`. Otherwise the
unload did not arrive whole: the page told the user, keeps the step and marks it "incomplete"; its
lines are those received, nothing is reconstructed, and a missing line can turn a difference (`~<tt>`) that
follows it into a wrong frame.

**A full step**: `full=1` in the head. The board's buffer filled up and the recording stopped at the
first line that no longer fitted (`PROTOCOL.md` § 3.2, "Le tampon plein"): the end of the step's gesture may be missing.
The page told the user; `# CAPTURE STOP:` is then `er range full` (the recording had stopped on its own
before it, `PROTOCOL.md` § 3.2).

A redone step replaces the old one in its place: the file has only the last one.

## 5. Reading the lines of a step

The rules of `PROTOCOL.md` § 3.2, "Lire un paquet", applied to **each step separately**: one line at a
time, top to bottom; a whole line (a frame, or its pieces `+<off>/<len>#<id>` reassembled) is the reference
for its direction and its type; a `~<tt>` line is reconstructed against it; the other lines have their shape from
`PROTOCOL.md` § 3. Each step is a recording of its own, started by its own `CAPTURE START`: its references
are its own (the first frame of each direction and each type is whole in it) and the `#<id>` numbering of the
pieces starts again from 1 in it. A reader therefore forgets its references and its pieces at each `=== step`.

`<t>` is the instant in milliseconds since the board started: it continues from one step to the next, unless the
board restarted between them.

## 6. What the file does not carry

- The commands the page sends during a step (its polling, the user's gestures): the recording
  contains what `LOG ALL` would write, not the USB line (`PROTOCOL.md` § 3.2).
- The page's log (Export button), which is another file.
- The page's version: the page does not know it; the user gives it in the issue's `page` field.
