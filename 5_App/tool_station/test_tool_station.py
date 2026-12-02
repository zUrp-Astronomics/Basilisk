#!/usr/bin/env python3
"""tool_station.py against a fake port, without pyserial.

`serial` is made unimportable and the port is injected into main(). The fake port plays the board as PROTOCOL.md § 3.1
describes it: `CUSTOM READ` -> `ok` and 16 bytes, the configuration in the 8th; `CUSTOM WRITE <h><b>` -> `ok` and 16
zeros, the configuration stored. It records each line it receives. The expected values (the lines sent, the bytes, the
texts in each language) are written here by hand. Run by run.sh, beside it (the `test` job of the CI).
"""
import io
import os
import re
import sys
import unittest

sys.modules["serial"] = None          # `import serial` raises ImportError: the test does not depend on pyserial
sys.dont_write_bytecode = True        # nothing written into the repository (__pycache__)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tool_station  # noqa: E402

ZEROS = " ".join(["00"] * 16)


class FakePort:
    """The board at the end of the USB line, a 135 in READY behind it."""

    def __init__(self, cfg=0x10, read_reply=None, write_reply=None, ignore_write=False, log_lines=False):
        self.cfg = cfg
        self.read_reply = read_reply      # a forced reply to CUSTOM READ (an error of the board)
        self.write_reply = write_reply
        self.ignore_write = ignore_write  # the lens returns the echo without storing (a value it refuses)
        self.log_lines = log_lines        # `* …` lines (LOG ON) before each reply
        self.lines = []
        self.out = []

    def write(self, b):
        line = b.decode("ascii")
        assert line.endswith("\n") and line.count("\n") == 1, line
        line = line[:-1]
        self.lines.append(line)
        if self.log_lines:
            self.out.append(b"* rx 12345 F0 1B 00 02\n")
        if line == "CUSTOM READ":
            r = self.read_reply or "ok 00 00 00 00 00 00 00 %02X 00 00 00 00 00 00 00 00" % self.cfg
        elif line.startswith("CUSTOM WRITE "):
            if not self.ignore_write:
                self.cfg = int(line[-2]) << 4 | int(line[-1])
            r = self.write_reply or "ok " + ZEROS
        else:
            r = "er nocap"
        self.out.append((r + "\n").encode("ascii"))

    def readline(self):
        return self.out.pop(0) if self.out else b""

    def reset_input_buffer(self):
        self.out.clear()


class FakePrompt:
    """The confirmation: records each question, returns the planned answer."""

    def __init__(self, answer):
        self.answer = answer
        self.prompts = []

    def __call__(self, prompt):
        self.prompts.append(prompt)
        return self.answer


# The environments the tests run in: each test sets the language it checks, never the one of the machine running it.
EN = {}
FR = {"LANG": "fr_FR.UTF-8"}


def run(argv, port, answer="y", env=EN):
    out = io.StringIO()
    ask = FakePrompt(answer)
    rc = tool_station.main(argv, port=port, ask=ask, out=out, env=env)
    return rc, out.getvalue(), ask


class Test(unittest.TestCase):
    def test_read(self):
        """--read sends CUSTOM READ alone, writes nothing, asks nothing, and says to replug the lens."""
        p = FakePort(cfg=0x10)
        rc, out, ask = run(["--read"], p)
        self.assertEqual(rc, 0)
        self.assertEqual(p.lines, ["CUSTOM READ"])
        self.assertEqual(out, "configuration read     : M1=AF M2=AP (0x10)\nUnplug then replug the lens.\n")
        self.assertEqual(ask.prompts, [])

    def test_write_both(self):
        """Both positions given: read, confirm, write (M1 << 4) | M2, read back, in that order."""
        p = FakePort(cfg=0x10)
        rc, out, ask = run(["--M1", "AP", "--M2", "MF"], p)
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 02", "CUSTOM READ"])
        self.assertEqual(p.cfg, 0x02)
        self.assertEqual(ask.prompts, ["Write to the lens's flash? [y/N] "])
        self.assertEqual(out, "configuration read     : M1=AF M2=AP (0x10)\n"
                              "configuration to write : M1=AP M2=MF (0x02)\n"
                              "configuration read back: M1=AP M2=MF (0x02)\n"
                              "Unplug then replug the lens.\n")

    def test_confirmation_shown_before_question(self):
        """The configuration read and the one to write are on screen before the question is asked."""
        p = FakePort(cfg=0x10)
        out = io.StringIO()
        seen = []

        def ask(prompt):
            seen.append(out.getvalue())
            return "yes"
        tool_station.main(["--M2", "MF"], port=p, ask=ask, out=out, env=EN)
        self.assertEqual(seen, ["configuration read     : M1=AF M2=AP (0x10)\nconfiguration to write : M1=AF M2=MF (0x12)\n"])
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 12", "CUSTOM READ"])

    def test_one_position_keeps_other(self):
        """One position given: the other is the one read from the lens, kept as is."""
        p = FakePort(cfg=0x21)
        rc, out, _ = run(["--M1", "af"], p)                          # M2 = AF, read back, kept
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 11", "CUSTOM READ"])
        p = FakePort(cfg=0x21)
        rc, out, _ = run(["--M2", "AP", "--yes"], p)                 # M1 = MF, read back, kept
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 20", "CUSTOM READ"])

    def test_refused_confirmation(self):
        """Anything but y/yes to the English question writes nothing; o and oui are French answers, refused here."""
        for answer in ("", "n", "no", "N", "x", "o", "oui"):     # o, oui: French answers to an English question
            p = FakePort(cfg=0x10)
            rc, out, ask = run(["--M1", "MF"], p, answer)
            self.assertEqual(rc, 1)
            self.assertEqual(p.lines, ["CUSTOM READ"], answer)
            self.assertEqual(p.cfg, 0x10)
            self.assertEqual(len(ask.prompts), 1)
            self.assertTrue(out.endswith("aborted: nothing is written.\nUnplug then replug the lens.\n"), out)

    def test_accepted_confirmation(self):
        """The answers that confirm a write, in each language, case and spaces ignored."""
        for env, answers in ((EN, ("y", "yes", " Y ", "YES")), (FR, ("o", "oui", "y", "yes", " O ", "OUI"))):
            for answer in answers:
                p = FakePort(cfg=0x10)
                rc, out, _ = run(["--M1", "MF"], p, answer, env)
                self.assertEqual(rc, 0, (env, answer, out))
                self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 20", "CUSTOM READ"], (env, answer))

    def test_refused_confirmation_fr(self):
        """Anything but o/oui/y/yes to the French question writes nothing."""
        for answer in ("", "n", "non", "N", "x"):
            p = FakePort(cfg=0x10)
            rc, out, ask = run(["--M1", "MF"], p, answer, FR)
            self.assertEqual(rc, 1)
            self.assertEqual(p.lines, ["CUSTOM READ"], answer)
            self.assertEqual(ask.prompts, ["Écrire dans la flash de l'objectif ? [o/N] "])
            self.assertTrue(out.endswith("abandonné : rien n'est écrit.\nDébrancher puis rebrancher l'objectif.\n"), out)

    def test_yes_skips_question(self):
        """--yes writes without asking."""
        p = FakePort(cfg=0x10)
        rc, _, ask = run(["--M1", "AF", "--M2", "AF", "--yes"], p, answer="n")
        self.assertEqual(rc, 0)
        self.assertEqual(ask.prompts, [])
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 11", "CUSTOM READ"])

    def test_factory_restore(self):
        """--M1 AF --M2 AP writes the factory configuration, 0x10."""
        p = FakePort(cfg=0x22)
        rc, _, _ = run(["--M1", "AF", "--M2", "AP", "--yes"], p)
        self.assertEqual(rc, 0)
        self.assertEqual(p.lines[1], "CUSTOM WRITE 10")
        self.assertEqual(p.cfg, 0x10)

    def test_nothing_to_write(self):
        """A configuration already in place is not written again."""
        p = FakePort(cfg=0x12)
        rc, out, ask = run(["--M2", "MF"], p)
        self.assertEqual(rc, 0)
        self.assertEqual(p.lines, ["CUSTOM READ"])
        self.assertEqual(ask.prompts, [])
        self.assertEqual(out, "configuration read     : M1=AF M2=MF (0x12)\n"
                              "already configured: nothing to write.\nUnplug then replug the lens.\n")

    def test_invalid_values(self):
        """An invalid command line exits 2 before anything is sent to the board."""
        for argv in (["--M1", "XX"], ["--M2", "3"], ["--M1", "M"], ["--M1"], [], ["--read", "--M1", "AF"], ["--yes"]):
            p = FakePort()
            err = io.StringIO()
            old, sys.stderr = sys.stderr, err
            try:
                with self.assertRaises(SystemExit) as e:
                    run(argv, p)
            finally:
                sys.stderr = old
            self.assertEqual(e.exception.code, 2, argv)
            self.assertEqual(p.lines, [], argv)

    def test_board_errors(self):
        """An error of the board, or a reply of the wrong form, stops the tool with exit 1 and is shown as received."""
        for reply in ("er nocap custom", "er nolens", "er busy boot", "er link timeout", "er link desync", "er link aborted", "ok 00 00"):
            p = FakePort(read_reply=reply)
            rc, out, ask = run(["--M1", "MF", "--yes"], p)
            self.assertEqual(rc, 1, reply)
            self.assertEqual(p.lines, ["CUSTOM READ"], reply)
            self.assertEqual(out, 'error: "CUSTOM READ": %s\n' % reply)
        p = FakePort(write_reply="er link aborted")
        rc, out, _ = run(["--M1", "MF", "--yes"], p)
        self.assertEqual(rc, 1)
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 20"])
        self.assertTrue(out.endswith('error: "CUSTOM WRITE 20": er link aborted\nUnplug then replug the lens.\n'), out)

    def test_no_reply(self):
        """A board that does not answer is reported, exit 1."""
        class Silent(FakePort):
            def readline(self):
                return b""
        p = Silent()
        rc, out, _ = run(["--read"], p)
        self.assertEqual(rc, 1)
        self.assertEqual(out, 'error: "CUSTOM READ": no reply from the board\n')

    def test_readback_mismatch(self):
        """A write the read-back does not confirm is an error: the lens echoes even a value it refuses."""
        p = FakePort(cfg=0x10, ignore_write=True)
        rc, out, _ = run(["--M1", "MF", "--yes"], p)
        self.assertEqual(rc, 1)
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 20", "CUSTOM READ"])
        self.assertTrue(out.endswith("configuration read back: M1=AF M2=AP (0x10)\n"
                                     "error: the configuration read back is not the one written\n"
                                     "Unplug then replug the lens.\n"), out)

    def test_unreadable_kept_position(self):
        """A position read above 2 is never kept: both positions must then be given."""
        p = FakePort(cfg=0x13)                                       # M2 read as 3: nothing to keep
        rc, out, ask = run(["--M1", "MF", "--yes"], p)
        self.assertEqual(rc, 1)
        self.assertEqual(p.lines, ["CUSTOM READ"])
        self.assertTrue(out.endswith("error: the kept position is not readable (M1=AF M2=?3 (0x13)): give --M1 and --M2\n"
                                     "Unplug then replug the lens.\n"), out)
        p = FakePort(cfg=0x13)
        rc, out, _ = run(["--M1", "MF", "--M2", "AP", "--yes"], p)  # both given: written
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.lines[1], "CUSTOM WRITE 20")

    def test_log_lines_skipped(self):
        """Journal lines (`* …`, LOG ON) are never taken for a reply."""
        p = FakePort(cfg=0x10, log_lines=True)
        rc, out, _ = run(["--M2", "MF", "--yes"], p)
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.cfg, 0x12)

    def test_rom_lines_before_first_reply(self):
        """ROM lines and noise after a board restart are never taken for a reply."""
        # Opening the port can restart the board: the lines of the ESP32-C3 ROM (its ordinary start-up, the board's
        # console being mute beyond it) and non-ASCII bytes arrive after the first command is sent, while its reply is
        # awaited. None is taken for the reply. The lines are those of ../test/test_app_vm.cjs, where their sources
        # are given:
        # - `ESP-ROM:esp32c3-api1-20210207`: captured on the board at port opening; no capture of this repository
        #   holds it (7_Docs/E-Mount/traces/sony-2.txt, its first line, shows the same on the ESP32-S3 bench board);
        # - `rst:0x15 (USB_UART_CHIP_RESET),boot:0xc (SPI_FAST_FLASH_BOOT)`: the form of the line,
        #   `rst:0xNN (REASON),boot:0xNN (MODE)`, and SPI_FAST_FLASH_BOOT, the normal boot from flash: esptool
        #   v4.8.1, docs/en/advanced-topics/boot-mode-selection.rst, § Boot Mode Message; 0x15 =
        #   USB_UART_CHIP_RESET: ESP-IDF v5.3.2, components/esp_rom/include/esp32c3/rom/rtc.h (RESET_REASON).
        #   [ASSUMED] the strapping value 0xc (chosen; the tool does not read the line);
        # - `SPIWP:0xee`, `mode:DIO, clock div:1`: esptool, same page, § Software Bootloader Header Info;
        # - `load:0x…,len:0x…`, `entry 0x…`: the form from the same page, § Software Bootloader Load Segments.
        #   [ASSUMED] the addresses and lengths (invented; those of our build's bootloader are not recorded);
        # - [ASSUMED] the non-ASCII bytes (00 FF FE 1B), invented.
        rom = [b"ESP-ROM:esp32c3-api1-20210207\r\n",
               b"rst:0x15 (USB_UART_CHIP_RESET),boot:0xc (SPI_FAST_FLASH_BOOT)\r\n", b"SPIWP:0xee\r\n",
               b"mode:DIO, clock div:1\r\n", b"load:0x3fcd5820,len:0x1714\r\n",
               b"load:0x403cc710,len:0x968\r\n", b"load:0x403ce710,len:0x2f9c\r\n", b"entry 0x403cc71a\r\n",
               b"\x00\xff\xfe\x1b\r\n"]

        class Rom(FakePort):
            def write(self, b):
                first = not self.lines
                FakePort.write(self, b)
                if first:
                    self.out[0:0] = rom
        p = Rom(cfg=0x21)
        rc, out, _ = run(["--read"], p)
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.lines, ["CUSTOM READ"])
        self.assertIn("M1=MF M2=AF (0x21)", out)
        self.assertEqual(p.out, [])
        p = Rom(cfg=0x10)
        rc, out, _ = run(["--M1", "MF", "--yes"], p)
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 20", "CUSTOM READ"])
        self.assertEqual(p.cfg, 0x20)

    def test_input_emptied_before_the_write(self):
        """A reply still waiting on the port is never taken for the reply to the next line: the input is emptied first."""
        # A line left by an earlier exchange, in the form of a reply, its 8th byte unlike the real one. Not emptied, it
        # is the one returned; emptied after the write, the real reply goes with it and the request gets no reply.
        p = FakePort(cfg=0x10)
        p.out.append(b"ok 00 00 00 00 00 00 00 21 00 00 00 00 00 00 00 00\n")
        reply = tool_station.Board(p).request("CUSTOM READ")
        self.assertEqual(reply, "ok 00 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00")
        self.assertEqual(p.lines, ["CUSTOM READ"])
        self.assertEqual(p.out, [])

    def test_endless_journal_bounded(self):
        """A request ends at its deadline even when the board never falls silent."""
        # The reply lost (`dropped`) and `*` lines without a pause (`LOG ALL` left on by the page): readline never
        # returns b"" on a silence. The request stops at its deadline, counted on the clock it is given (here 10 ms
        # per clock reading, one per line read: 3 s after 300 lines), and says so.
        class Flood:
            def __init__(self):
                self.reads = 0
                self.lines = []

            def reset_input_buffer(self):
                pass

            def write(self, b):
                self.lines.append(b.decode("ascii"))

            def readline(self):
                self.reads += 1
                if self.reads > 100000:
                    raise AssertionError("la demande ne s'arrête pas")
                return b"* rx 12345 F0 1B 00 02\n"

        class Clock:
            def __init__(self):
                self.t = 1000.0

            def __call__(self):
                self.t += 0.01            # the clock moves 10 ms at each reading
                return self.t
        p = Flood()
        board = tool_station.Board(p, clock=Clock())
        with self.assertRaises(tool_station.Error) as e:
            board.request("CUSTOM READ")
        self.assertEqual(e.exception.args, ("no_reply", "CUSTOM READ"))
        self.assertEqual(p.lines, ["CUSTOM READ\n"])
        self.assertLessEqual(p.reads, 301)
        self.assertGreaterEqual(p.reads, 299)

    def test_man(self):
        """--man prints the English manual page, with the facts the user needs before writing to the lens."""
        p = FakePort()
        rc, out, _ = run(["--man"], p)
        self.assertEqual(rc, 0)
        self.assertEqual(p.lines, [])
        for needle in ("0x40 'P' 0xFA", "0x40 'P' 0x38", "0x30 + configuration", "(M1 << 4) | M2", "0 = APERTURE (AP), 1 = AF, 2 = MF",
                       "RAM", "CUSTOM READ", "CUSTOM WRITE", "0x10: M1 = AF, M2 = APERTURE", "--M1 AF --M2 AP", "1.06",
                       "AT THE USER'S OWN RISK", "LensType2 code 8", "boot_state=ready", "UNPLUG THEN REPLUG THE LENS", "pyserial",
                       "the board then refuses CUSTOM", '"er link desync" (CUSTOM refused, nothing is sent to the lens',
                       'since an\n    "er link timeout", an "er link bus" or an "er link aborted" with the lens left plugged in',
                       '"er link aborted"\n    (the lens was removed, or the board lost its telemetry',
                       '"er link bus"\n    (sending to the lens failed: nothing went out, or the command may have gone out',
                       'the board then refuses CUSTOM, "er link desync"',
                       "if it was not removed, unplug then replug the lens"):
            self.assertIn(needle, out, needle)

    def test_man_fr(self):
        """--man prints the French manual page, with the same facts."""
        p = FakePort()
        rc, out, _ = run(["--man"], p, env=FR)
        self.assertEqual(rc, 0)
        self.assertEqual(p.lines, [])
        for needle in ("0x40 'P' 0xFA", "0x40 'P' 0x38", "0x30 + configuration", "(M1 << 4) | M2", "0 = APERTURE (AP), 1 = AF, 2 = MF",
                       "RAM", "CUSTOM READ", "CUSTOM WRITE", "0x10 : M1 = AF, M2 = APERTURE", "--M1 AF --M2 AP", "1.06",
                       "AUX RISQUES DE L'UTILISATEUR", "LensType2 8", "boot_state=ready", "DÉBRANCHER PUIS REBRANCHER", "pyserial",
                       "la carte refuse ensuite CUSTOM", "« er link desync » (CUSTOM refusé, rien n'est envoyé à",
                       "depuis un « er link timeout », un « er link bus » ou un « er link aborted » de l'objectif resté\n    branché",
                       "« er link aborted » (l'objectif a été retiré, ou la carte a perdu sa télémétrie",
                       "« er link bus » (l'envoi à l'objectif a échoué : rien n'est\n    parti, ou la commande a pu partir",
                       "la carte refuse ensuite CUSTOM,\n    « er link desync »",
                       "s'il n'a pas été retiré, débrancher puis\n    rebrancher l'objectif"):
            self.assertIn(needle, out, needle)

    def test_help_is_the_manual(self):
        """--help prints the manual page of the language."""
        for env, manual in ((EN, tool_station.MANUAL_EN), (FR, tool_station.MANUAL_FR)):
            out = io.StringIO()
            old, sys.stdout = sys.stdout, out
            try:
                with self.assertRaises(SystemExit) as e:
                    tool_station.main(["--help"], port=FakePort(), env=env)
            finally:
                sys.stdout = old
            self.assertEqual(e.exception.code, 0)
            self.assertIn(manual, out.getvalue())

    def test_french_run(self):
        """A run in French: the same exchanges with the board, the texts in French."""
        p = FakePort(cfg=0x10)
        rc, out, ask = run(["--M1", "AP", "--M2", "MF"], p, "oui", FR)
        self.assertEqual(rc, 0, out)
        self.assertEqual(p.lines, ["CUSTOM READ", "CUSTOM WRITE 02", "CUSTOM READ"])
        self.assertEqual(ask.prompts, ["Écrire dans la flash de l'objectif ? [o/N] "])
        self.assertEqual(out, "configuration lue      : M1=AF M2=AP (0x10)\n"
                              "configuration à écrire : M1=AP M2=MF (0x02)\n"
                              "configuration relue    : M1=AP M2=MF (0x02)\n"
                              "Débrancher puis rebrancher l'objectif.\n")
        rc, out, _ = run(["--M1", "AP", "--M2", "MF"], p, env=FR)
        self.assertEqual(rc, 0)
        self.assertEqual(out, "configuration lue      : M1=AP M2=MF (0x02)\n"
                              "déjà configuré : rien à écrire.\nDébrancher puis rebrancher l'objectif.\n")

    def test_french_errors(self):
        """The errors in French; the board's tokens stay as they are."""
        rc, out, _ = run(["--read"], FakePort(read_reply="er nocap custom"), env=FR)    # the board's token, as is
        self.assertEqual(rc, 1)
        self.assertEqual(out, "erreur : « CUSTOM READ » : er nocap custom\n")

        class Silent(FakePort):
            def readline(self):
                return b""
        rc, out, _ = run(["--read"], Silent(), env=FR)
        self.assertEqual(out, "erreur : « CUSTOM READ » : pas de réponse de la carte\n")
        rc, out, _ = run(["--M1", "MF", "--yes"], FakePort(cfg=0x10, ignore_write=True), env=FR)
        self.assertEqual(rc, 1)
        self.assertTrue(out.endswith("erreur : la configuration relue n'est pas celle écrite\n"
                                     "Débrancher puis rebrancher l'objectif.\n"), out)
        rc, out, _ = run(["--M1", "MF", "--yes"], FakePort(cfg=0x13), env=FR)
        self.assertEqual(rc, 1)
        self.assertEqual(out, "configuration lue      : M1=AF M2=?3 (0x13)\n"
                              "erreur : la position gardée n'est pas lisible (M1=AF M2=?3 (0x13)) : donner --M1 et --M2\n"
                              "Débrancher puis rebrancher l'objectif.\n")

    def test_command_line_errors(self):
        """The command-line errors in the language of the environment."""
        for env, argv, text in ((EN, ["--M1", "XX"], 'AF, MF or AP, not "XX"'),
                                (FR, ["--M1", "XX"], "AF, MF ou AP, pas « XX »"),
                                (EN, ["--yes"], "--read, or --M1 and/or --M2 (not both); --man for the manual page"),
                                (FR, ["--yes"], "--read, ou --M1 et/ou --M2 (pas les deux) ; --man pour la page de manuel")):
            err = io.StringIO()
            old, sys.stderr = sys.stderr, err
            try:
                with self.assertRaises(SystemExit) as e:
                    run(argv, FakePort(), env=env)
            finally:
                sys.stderr = old
            self.assertEqual(e.exception.code, 2)
            self.assertIn(text, err.getvalue())

    def test_language(self):
        """The language of the environment, by POSIX precedence."""
        # POSIX precedence: the first non-empty of LC_ALL, LC_MESSAGES, LANG decides; French only if it starts with fr.
        for env, lang in (({}, "en"), ({"LANG": ""}, "en"), ({"LANG": "C"}, "en"), ({"LANG": "en_US.UTF-8"}, "en"),
                          ({"LANG": "de_DE.UTF-8"}, "en"), ({"LANG": "fr_FR.UTF-8"}, "fr"), ({"LANG": "fr"}, "fr"),
                          ({"LC_MESSAGES": "fr_CA.UTF-8"}, "fr"), ({"LC_ALL": "fr_BE.UTF-8"}, "fr"),
                          ({"LC_ALL": "C", "LANG": "fr_FR.UTF-8"}, "en"),
                          ({"LC_MESSAGES": "en_GB.UTF-8", "LANG": "fr_FR.UTF-8"}, "en"),
                          ({"LC_ALL": "fr_FR.UTF-8", "LC_MESSAGES": "en_GB.UTF-8", "LANG": "en_US.UTF-8"}, "fr"),
                          ({"LC_ALL": "", "LC_MESSAGES": "", "LANG": "fr_FR.UTF-8"}, "fr"),
                          ({"LC_ALL": "", "LC_MESSAGES": "fr_FR.UTF-8", "LANG": "en_US.UTF-8"}, "fr")):
            self.assertEqual(tool_station.language(env), lang, env)

    def test_every_text_in_both_languages(self):
        """Every displayed text exists in both languages, different, with the same inserted values."""
        # A missing translation, or one left as the copy of the other, fails here; both versions take the same values.
        for key, text in tool_station.TEXTS.items():
            self.assertEqual(sorted(text), ["en", "fr"], key)
            self.assertTrue(text["en"] and text["fr"], key)
            self.assertNotEqual(text["en"], text["fr"], key)
            self.assertEqual(re.findall(r"%.", text["en"]), re.findall(r"%.", text["fr"]), key)

    def test_no_pyserial_needed(self):
        """pyserial is imported only to open a real port."""
        with self.assertRaises(ImportError):
            tool_station.open_port("/dev/null")


if __name__ == "__main__":
    unittest.main(verbosity=1)
