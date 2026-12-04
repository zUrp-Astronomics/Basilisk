# emount-bench — the repository's working environment

Board driving Sony E-mount lenses for astrophotography, exposed to Ekos/INDI: the v1.0 board (bare
ESP32-C3FH4). Target no. 1: **Samyang AF 135 F1.8 FE**.

This file changes only if a convention, a command, a pitfall or a rule in force changes; what a ticket
did goes in its commit messages. The firmware's behaviour is not
here: it is in `7_Docs/PROTOCOL.md` (the USB contract), the workshop's spec (states, decisions) and the
code headers.

## Conventions

### Prohibitions — non-negotiable

- **Never a write to a lens's memory, outside the exceptions decided by the human.**
  `bench_core` is the last barrier: everything the board sends to the lens goes through it,
  and what it does not list is refused. The exact list, exceptions included, is in
  `4_Firmware/components/bench_core/bench_core.c` and `7_Docs/PROTOCOL.md`. It is an **interlock**, in
  the Therac-25 sense: it does not become an option, it is not bypassed "just to test",
  and its tests (`4_Firmware/sim/test/test_bench_core.c`, `send_guard.sh`) stay. A new command
  enters the list through a ticket: with the proof, on the decompiled code, that it writes
  nothing; or, if it writes, on the human's express decision, reserved to the declared model he
  named. The decompiled code stays private: `bench_core.c` describes each subcommand, admitted or
  refused, in protocol terms, and refers to the published proof, `7_Docs/E-Mount/samyang.md`
  (§ 6.3 the subcommands, § 7.2 the map of writes); the ticket that opens an entry writes
  what it established in the document of `7_Docs/E-Mount/` that corresponds to it, according to its rules. A
  bricked lens does not get un-bricked.
- **No modification of the user's `samyang-reverse` repository.**
- **No pull request to indilib.**
- **`PROTOCOL.md` is the contract**, not documentation. Frozen: `f r e a d s c` compatible with
  Pinefeat byte for byte (replies ≤ 15 characters, never `ok` in an error), Moonlite
  fallback intact. `v` is not part of it: it returns the version of the board's firmware, `<major>.<minor>`,
  without suffix (the human's decision). The rest evolves when it brings something, and
  `PROTOCOL.md` changes in the same commit as the code.
- **The board never speaks first**: the `* …` events only after `LOG ON`.
- **A driver sends a non-standard message only to a lens recognised by signature**: an FE
  24-105 G that receives a `'V'` goes into a storm of `0x02` until the power is cut.
- **Limits measured, never coded**: nothing assumes a lens model, no rest position
  hard-coded. (Sole exception, the previous one: the signature that allows a driver to speak.)

### Method

- **Embedded code: simple, robust, reliable, no frills** (the human). No function that does not
  make the board work better. A test defends a real behaviour of the firmware or an observed
  defect, never an imagined problem. A rule of this file comes from the human or from a
  demonstrated technical fact, and one can say which.
- One transformation, one commit, one green suite (the commands of § Test). No batches, no
  "while I'm at it".
- Do not refactor what was paid for by an incident: the complexity it left encodes knowledge
  that review will not find again.
- Write the invariant before the code.
- A guard is never justified by "it does not break without it", but by the case it
  defends, named, and the place where that case is demonstrated.
- No abstraction for a hypothetical future; the second use case justifies it, the first
  never.
- No dependency to save twenty lines. **The firmware has none outside ESP-IDF** —
  it is a property, not an accident. The development tooling has some, and they never run
  on the board: Playwright pinned in `package.json` (`5_App/test/test_app.js`), Python 3
  (`tool_station` and its test, the generator of the names table, the releases' `manifest.json`, the NVS
  guard and their test, the test of the pin map (`4_Firmware/sim/test/test_pins.py`), the demonstration of the INDI
  driver), Node (the app's tests), libindi 2 and astyle (the
  demonstration of the INDI driver).
- Say when we do not know. Without hardware, we assert no behaviour of the lens: we say
  what the host tests prove, and against which fake lens.
- `PROJECT_VER` (`4_Firmware/CMakeLists.txt`) is bumped **before** building a binary that is delivered,
  otherwise it carries the old version.
- **There is no freeze**: the firmware is modified by ticket, like the rest ("buggy code gets
  fixed", the human).
- **What judges in place of the hardware**: the CI (suites of § Test, builds), the fake lenses of
  `4_Firmware/sim` (fake 135, fake F051) and its fake SHT40. They say what our firmware does against our
  model of the lens or the sensor; what the model simplifies or fixes without a source is declared in its source (at
  the head of `sim/lens135.c`, of `sim/lens_std.c` and of `sim/sht40_sim.h`, `[ASSUMED]` parameters of `sim/lens_std.h`,
  § Comments rule 9). This
  file does not say what was validated on hardware.
- **Before writing in `4_Firmware/`, code or tests: `7_Docs/SUITES.md`** (a single list of
  sources, expected values written by hand, every mutant killed, findings of `test_std`, fake lenses, PHY
  simulated and scripted, in-memory store, arguments of the programs).

### Guards

A value is validated once: at the boundary where it enters, by the component that is its single source. Past that
boundary it is deemed safe: no consumer checks it again. Any guard downstream on that value is to be removed (the
human's decision, 2026-11-05).

A guard is removed when three conditions hold:

1. **A single source**: the value has one identified producer.
2. **A boundary that validates**: that producer really establishes what the guard checks. If it does not, the guard
   is not redundant: it points at a hole in the boundary, and the validation moves to the boundary instead of the
   guard simply being removed.
3. **Nothing invalidates it afterwards**: the value neither changes meaning nor goes stale between the boundary and
   the guard.

The third condition is the only one that can save a downstream guard. A lens position validated on reception can be
stale after the lens is removed: the guard then does not revalidate the value, it tests whether the data is still
alive. It stays, as a test of state, not as a validation.

**What a judge concludes from this.** A check absent downstream of a boundary that already validates is not a defect,
and not missing defensive programming. A validation of external input repeated downstream is a defect. When the
boundary does not establish what is needed, the finding is the hole at the boundary, not a missing downstream check. A
guard that condition 3 keeps is a test of state, not a repeated validation.

**How this sits with the neighbouring rules.**

- *"A guard is never justified by "it does not break without it"…"* (§ Method). That line asks of any guard the case it
  defends, named and demonstrated. A case the boundary has already excluded is not one a downstream guard can name;
  staleness under condition 3 is one it can. The line also holds for removal: the three conditions decide it, and tests
  that pass without the guard prove nothing, since they may miss the case (`7_Docs/DOCTRINE.md` § Pay for simplicity).
- *"Do not refactor what was paid for by an incident"* (§ Method). A guard left by an incident is not exempt, and it is
  not removed by a clean-up that ignores the incident: the conditions are checked against what the incident showed. If
  it showed that the boundary lets the case through, condition 2 fails and the validation moves to the boundary. If it
  showed that the value goes stale, condition 3 fails and the guard stays as a test of state. If the three hold, the
  guard goes and the knowledge stays, stated as a hazard at the boundary that defends it (§ Comments, rule 3).
- *The `bench_core` interlock* (§ Prohibitions). `bench_core` is a barrier named ahead of the lens, so it is a boundary,
  not a downstream guard: it is where a frame's right to reach the lens is established. This section gives no ground to
  remove, bypass or weaken it.

### Comments

Every comment of the code face follows these rules (the human's decision, 2026-11-02: "top repo level, not agent
comments"): C, headers, CMake, shell, Python, JavaScript, HTML comments, YAML comments, the `#`/`=` explanatory lines
of the mutant and fault lists. Strings, messages, log lines and literals are not comments and are outside these rules.
The bar: a reader who has never heard of how this repository was produced finds, in each comment, something the code
cannot tell them, said once, plainly, and still true.

1. **English**, plain technical prose, present tense, short sentences. No shouting: no words in capitals for
   emphasis, no `⚠`, no emoji.
2. **A comment says what the code cannot**: the reason; the contract (preconditions, return values and errors, units
   and ranges, ownership, the context it runs in — ISR, task, host); the invariant; the external fact it relies on;
   the hazard a non-obvious line defends against. A comment that restates the next line is removed. A reason, an
   invariant or a contract is never removed: if its wording is poor, it is rewritten.
3. **Present state only.** No ticket, issue or PR numbers; no dates; no history words (previously, now, no longer,
   fixed, revised, added, removed, was); no review, audit or phase labels used as history (`M4`, `S10`, `C2`, `R09`,
   `V1`, "criterion 3"): where a change comes from, "fixed in R09", a batch. What was learned from an incident is stated
   as the hazard it is, not as the story of the incident. A finding of a report published in the repository, cited
   with the report's file name ("FZ1 of V1-defauts-contrats.md"), is not such a label but a reference (rule 5).
4. **No production meta.** No author, agent or role names (engineer, architect, scoper, reviewer, qualifier, fleet,
   LCARS, Codex, Claude); no "the human" (state the fact; if a person must appear, "the author"); no reference to
   material outside the repository (the workshop, its spec, plans, scratchpad, briefs, private analyses).
5. **Durable references**: a public document by section (`7_Docs/E-Mount/protocol.md § 3.3`), a datasheet, a
   captured trace file of the repository, or a symbol. Never `file:line` into code or a document that changes: it
   rots. Two references are admitted besides:
   - a line of a frozen captured trace of `4_Firmware/traces/` or `7_Docs/E-Mount/traces/`, in the forms defined at
     the head of `4_Firmware/sim/lens135.c` (`full:67`, `reboots:538`, `7_Docs/E-Mount/traces/sony.txt line 11`): a
     frozen file does not move, and these lines are the provenance of the fake lenses;
   - a finding of a report published in the repository (`C01`, `FZ5` of `4_Firmware/verification/V1-defauts-contrats.md`),
     cited with the report's full path, or with its file name alone when that name is unique in the repository, in
     the same comment or in the file head the citation falls under: a published report is as public and durable as a
     section of a document.
6. **File heads.** No `SOURCE:` / `AUTHOR:` / `DATE:` / `STATUS:` block. A file opens with what it is and its role, in
   a few lines (C: a block comment; Python: the module docstring; shell: right after the shebang). Who runs it is
   said when it is not obvious ("run by `4_Firmware/run.sh`").
7. **Public interfaces.** Each function, type and macro exported by a header (`4_Firmware/include/bsk_*.h` and the
   component headers) carries its contract next to its declaration.
8. **Tests.** Each test case states the behaviour it pins and the rule it defends, not how the defect was found.
9. **One marker vocabulary, in English.** `[ASSUMED]` marks a model parameter that no source establishes. It is the only
   marker for that: a marker in another language is rewritten to it.

What a change of comments does not touch:

- **The code.** Once comments are stripped, the code is identical, token for token, unless the ticket names the
  exception (a CMake function name, the anchors of `faults.txt` that match comment text).
- **Upstream code**: `6_Driver/indi/pinefeat_cef.{h,cpp}` and `6_Driver/indi/patches/` follow indilib's conventions,
  and their identity is checked by `6_Driver/indi/test.sh`.
- **Files that others own**: `.github/workflows/zurp-site.yml` and `9_Assets/zurp.yml` (the org's).
- **Dated reports** (`RAPPORT*`, `V1*`, `V2*`, `TRUST*`): their `file:line` citations stay as written.

### Doctrine

`7_Docs/DOCTRINE.md` governs the trade-offs. The minimum to retain from it:

- The criterion is **irreversibility**: a firmware in a ring, on a mount, in a field,
  at three in the morning, has no rollback.
- **Delete > simplify > shorten.** A deleted line is not tested, does not regress,
  cannot be wrong.
- **Over-specified, under-implemented.** Rigour in the specification, economy in the code.
- **A minor seen is a defect.** If a category "seen, judged unimportant" exists, the word
  "clean" no longer carries information.
- The host suites are not a safety net: **they are the review board**. Nothing weakens them.

### Paths, scripts, repository

- Every script and every test resolves its paths from its own location, never from the
  current directory: a script runs from any directory, and a test program
  receives as an argument, mandatory, what it reads outside its directory. The CI calls only one
  entry script per component, which lives in that component (`5_App/run.sh`, `4_Firmware/run.sh`,
  `4_Firmware/build.sh`, `5_App/tool_station/run.sh`, `6_Driver/indi/build.sh`, `6_Driver/indi/test.sh`). A
  component that reads a file of another declares it in one line of its entry script, and nowhere else.
- **Who keeps the shop window.** The `README.md` belongs to the project, and the org only makes a style pass on it so
  that it stays homogeneous across its products (the human, 2026-10-20). The manual of the product page, `9_Assets/manual/`,
  belongs to the project, in the format the site sets (file names, front matter, images: the `content/README.md` of the
  site's repository; the site's architect, with the human's agreement, 2026-10-20). The sheet `9_Assets/zurp.yml` is in
  the site's format, and its `status` changes only on the human's express decision. The org keeps `LICENSE`,
  `LICENSE-HARDWARE`, `.github/workflows/zurp-site.yml`, the poster and the other images of `9_Assets/`. The licences,
  exceptions included, are in `README.md` (§ License): `LICENSE` is the GPL-3.0, `LICENSE-HARDWARE` the OCL v1.1,
  `6_Driver/indi/` under LGPL 2.1.
- The tree and the naming of the board files follow the org's README kit, section
  "Arborescence et nommage des dépôts produit": https://github.com/zUrp-Astronomics/.github/blob/main/readme-kit/README.md

## Build

Firmware ESP-IDF 5.3.2, one target: `esp32c3` (the v1.0 board). `4_Firmware/` is built by
`bash 4_Firmware/build.sh`, without argument (ESP-IDF environment loaded: `. "$IDF_PATH/export.sh"`; in
`4_Firmware/build/esp32c3`, sdkconfig included; fails if the console is not mute, or if an entry of
`flash_args` writes to the `nvs` partition of the build's table: `4_Firmware/nvs_guard.py`), CI job `firmware-build`,
which publishes at every run, PRs included, the artefact `firmware-esp32c3`: the folder
`4_Firmware/build/esp32c3/artefact/` that `build.sh` fills, flat — `basilisk_FW-v<PROJECT_VER>-esp32c3.bin`,
`-bootloader.bin`, `-partition-table.bin`, `flash_args` on these names, the single image `-full.bin` (at 0x0; it
resets the NVS, hence the mark, to zero) and `flash.sh`/`flash.cmd` (templates in `4_Firmware/flash/`, which
write only `flash_args`). They are retrieved from the run's page, or through
the API: `GET /api/v1/repos/fleet/basilisk/actions/artifacts`, then `…/artifacts/<id>/zip`. Each
component carries its invariants and its pitfalls in comments, in its `.c` and its `.h`. The old firmware
(the v1) is no longer in the repository: it is archived in the workshop, `sources/firmware-v1/`.

**Target.** The v1.0 board is a bare ESP32-C3FH4 (one core, 4 MB of flash, switched lens rails, EN
active at 0). The bench XIAO ESP32-S3 is withdrawn from the project, and all tasks are pinned to
core 0 (the human's decisions). The pins are in the C3's table (`components/phy/pins.h`), polarities
of the EN and of the LED included; another target does not compile. The settings are in `sdkconfig.defaults`,
those that belong to the C3 in `sdkconfig.defaults.esp32c3` (flash, RTC clock). The ESP-IDF console is mute (log levels at NONE, bootloader included, `sdkconfig.defaults`).
`CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD=y` (`sdkconfig.defaults`) is required by the `esp_timer`
called back in interrupt context by `components/phy/phy.c` (the debounce of D2).

**Map of the components.** Shared headers in `4_Firmware/include/bsk_*.h`, private ones beside their `.c`.
An arrow says "calls"; none goes upwards. The tasks, and who may call what from which one:
the header of each component (`bsk_session.h`, `bsk_host.h`, `bsk_journal.h`, `bsk_store.h`, `bsk_sensor.h`).

- `main/main.c` (`app_main`, the SESSION task): the loop of steps — `bsk_session_step`,
  `bsk_host_observe`, `bsk_session_real` (the real instant of the commands that USB then deposits),
  `bsk_host_usb_service`, `bsk_led_board_service`.
- `host` (HOST: `host.c`, `lens_names.c` in pure C; `host_usb.c`, the board's USB) -> `session`,
  `journal`, `led`, `sensor`: the USB line of `PROTOCOL.md`.
- `sensor` (`sht40.c` in pure C, the SHT40 on an I2C bus driven by hand; `sensor_board.c`, its lines and its reading
  task on the board): called by `main` (the init) and `host` (the measurement); calls no
  other component of the firmware.
- `led` (`led.c` in pure C, the values of the patterns at the head of the file; `led_board.c`, the board's PWM)
  -> `session` (the snapshot only).
- `session` -> `txn`, `phy`, `journal`, `store`. The supervisor `session.c` -> `lens_rx`, `motion`, `ring`,
  `mark`, `drive`, `still`, `cmd`, `init`, `restore`; `cmd.c` (the command box and the barrel button)
  -> `motion`, `mark`, `ring`, `lens_rx`; `init.c` (the init sequence) -> `txn`, `lens_rx`, `journal`;
  `restore.c` (the return to the mark) -> `motion`, `mark`, `lens_rx`, `journal`, `init`; `motion.c` (MOTION)
  -> `drive`, `lens_rx`, `still`; `ring.c` (the ring) -> `txn`, `lens_rx`; `mark.c` (the mark) ->
  `store`, `lens_rx`; `drive.c` (the focus setpoint) -> `txn`; `still.c`, the stillness.
  `lens_rx.c` is the only decoder of the received frames: one more published field is added there, without touching
  `session.c`.
- `txn` (TRANSACTION) -> `bench_core`, `journal`; `bench_core` -> `phy`; `journal` -> `phy_common`
  (`fr_encode`); `store` -> NVS; `phy` -> the ESP-IDF drivers. `phy_common.c` is common to the board's PHY
  (`phy.c`) and to the simulated PHY (`sim/phy_sim.c`).
- `bench_core` is the only caller of `bsk_phy_send` (`sim/test/send_guard.sh`); SESSION commands
  the PHY's rails, lines, BODY_CS, the VD and reads its events, never the transmit.

## Test

    bash 5_App/run.sh                   # 5_App/ (the bench page): job `test`
    bash 5_App/tool_station/run.sh      # 5_App/tool_station/: job `test`
    bash 4_Firmware/run.sh              # 4_Firmware/: job `firmware`

## Doc

Readings, in order: `7_Docs/DOCTRINE.md` (why the code is written the way it is),
`7_Docs/PROTOCOL.md` (the contract), `7_Docs/SUITES.md` (what each suite of § Test plays and what the
suite of `4_Firmware/` imposes on whoever writes there). Elsewhere: `7_Docs/E-Mount/` (E-mount interoperability,
index and reading order in its `README.md`), `7_Docs/MANUAL.md`, `6_Driver/indi/README.md`,
`7_Docs/TRUST.md` (the firmware's trust report; in French, `7_Docs/TRUST.fr.md`). The work queue is
`/home/projects.workshop/basilisk/backlog.md` (workshop side, outside the product).

## Harness

5_App/test/ 5_App/run.sh 5_App/tool_station/test_tool_station.py 5_App/tool_station/run.sh 4_Firmware/traces/ 4_Firmware/sim/test/ 4_Firmware/run.sh

## Gotchas

- **Prerequisites of `5_App/run.sh`**: node; for `5_App/test/test_app.js`, the module
  `playwright` (`npm install` at the root, version pinned in `package.json`) and a Chromium under
  `/opt/pw-browsers/chromium-*/chrome-linux/chrome` or designated by `CHROMIUM_PATH`. In CI (and in the
  probe), `.gitea/setup_host.sh` installs all of that OUTSIDE `$HOME`: the probe plays the suite under `env -i`
  with a blank `HOME`.
- **Playwright is pinned to 1.49.1 on purpose**: `test_app.js` looks for the `chrome-linux` layout
  under `/opt/pw-browsers`. A version upgrade may change it; `.gitea/setup_host.sh` checks it.
- **Same image, same tooling** for the `test` job of `ci.yml` and for `probe-test-relevance.yml`
  (`catthehacker/ubuntu:act-latest` + `.gitea/setup_host.sh`): change one, change the other.
- **Same image, same build** for the `firmware-build` job of `ci.yml` and the `build` job of
  `.github/workflows/firmware.yml`, its copy for GitHub (`espressif/idf:v5.3.2`, `4_Firmware/build.sh`, artefact
  `firmware-esp32c3`): change one, change the other. The GitHub workflow plays no test and runs only
  on GitHub. Publication follows the org's norm: on the push of a `v*.*.*` tag (set by Starfleet, under the
  human's account; never by Basilisk), its `release` job creates the tag's release with five files,
  `basilisk_<version>_esp32c3.bin` (the artefact's `-full.bin` image, renamed), `manifest.json` (ESP Web Tools,
  written by `4_Firmware/manifest.py`, played by `bash 4_Firmware/run.sh`: `sim/test/test_release.py`),
  `basilisk_<version>_esp32c3_flash.zip` (the artefact's files that flash without erasing the mark:
  `flash_args`, its three `.bin`, `flash.sh`, `flash.cmd`),
  `basilisk_<version>_bench.html` (the exact copy of `5_App/emount-bench.html` at the tag) and
  `Basilisk-v<board version>_fab.zip` (the files that the Files table of `1_Board/README.md` names, under the board's
  version that their names carry, never the tag's: the org's guide, `<Product>-v<version>_fab.zip`), then wakes the org's site
  (secret `ZURP_SITE_DISPATCH`). The site copies the `manifest.json` and the image of the latest release and shows the
  install button (ESP Web Tools) on the product page, https://zurp-astronomics.github.io/basilisk/. This
  button writes the image at 0x0 and therefore resets the mark to zero (accepted by the human). The bench of the same release, the
  site publishes it as is on the product page: it recognises it
  by the exact suffix `_bench.html`, and publishes none if the release carries two. The flash procedure, product
  page first, manual routes next, is in `README.md` § Flash; it refers to the product page, never to
  the URL of a manifest, which changes at every release. The published version is the tag without its "v": the tag
  `v1.0.1` names the release and publishes `1.0.1`, in the file names and the `"version"` of `manifest.json`, which
  keeps that name (the org's norm, `<product>_<version>_<target>`); `PROJECT_VER` stays `<major>.<minor>`.
- **`6_Driver/indi/` is INDI's upstream plus two patch series, and the CI demonstrates it outside § Test**: the
  driver is indilib's `pinefeat_cef`, then `patches/fixes/`, then `patches/basilisk/`; its two files and the
  patches change in the same commit (its README, § "Redoing a series"). The `indi` job (image `ubuntu:26.04`)
  installs **libindi 2** from INDI's PPA (`ppa:mutlaqja/ppa`, 2.2.5 as of 2026-10-19; it publishes it only for 26.04; the
  version judged is the one it serves on the day of the run), plays `6_Driver/indi/build.sh` (`cmake` then `make`, pkg-config,
  only `indidriver` linked), then `6_Driver/indi/test.sh`: the series checked against the upstream (blob identifiers) and against
  indilib's style (astyle), then the upstream, the upstream and the fixes, and the driver played under libindi against a fake
  Pinefeat, the driver against a fake Basilisk (`test/test_driver.py`). `test.sh` is not in § Test: the probe
  replays § Test in the image of the `test` job, where libindi 2 does not exist. No libindi 1.9.9 shim (the
  human's decision: "we don't build for the past"). The binary carries the upstream's name, `indi_pinefeat_cef_focus`:
  installed under `/usr/local`, never under `/usr`, where it would silently replace the package's.
- **The table of lens names is generated**: `4_Firmware/components/host/lens_names.c` and the table
  `LENS_NAMES` of `5_App/emount-bench.html` come out of `4_Firmware/gen_lens_names.py` (ExifTool `Sony.pm`,
  downloaded, or a local `Sony.pm` as argument). Regenerate, do not edit by hand; no suite
  plays the generator.
- `5_App/test/test_app.js`: any `pageerror` (uncaught JavaScript exception in the page) is
  displayed and counted as a failure, even if the functional checks pass. Do not
  report it through `process.exitCode`: the final `process.exit(fails ? 1 : 0)` would overwrite it.
- **The boot hang** observed once by the web session **is not attributed to the code**: a worn USB
  cable and Dupont wires on a proto are the leading hypotheses; it becomes a software defect again
  only if it reappears with sound wiring (no trace of it is in the repository).
