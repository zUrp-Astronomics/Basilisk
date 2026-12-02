#!/usr/bin/env python3
"""Read and write the configuration of the Custom switch of the Samyang AF 135, through the emount-bench board.

A user's tool, outside the firmware, built on the lab command `CUSTOM` (PROTOCOL.md § 3.1). Only the board holds the
E-mount bus: the tool talks to the board alone, over its USB line, and knows of the lens's protocol only what its
manual page says. pyserial (requirements.txt) is imported only to open a real port: main() accepts a port already
open (the tests give it a fake one). Tested by test_tool_station.py (run.sh, the `test` job of the CI).
"""

import argparse
import os
import re
import sys
import time

MANUAL_FR = """\
NOM
    tool_station.py - lire et écrire la configuration du commutateur Custom (M1, M2) du Samyang AF 135 F1.8 FE

SYNOPSIS
    python tool_station.py --read [--port PORT]
    python tool_station.py [--M1 AF|MF|AP] [--M2 AF|MF|AP] [--yes] [--port PORT]
    python tool_station.py --man

DESCRIPTION
    Le Samyang AF 135 F1.8 FE a un commutateur à deux positions, M1 (en haut) et M2 (en bas). Ce que fait
    chaque position est une configuration rangée dans la mémoire flash de l'objectif :
        AF  mise au point automatique ;
        MF  mise au point manuelle à la bague ;
        AP  la bague règle l'ouverture (APERTURE).
    L'outil de Samyang (Lens Station) la règle ; celui-ci le fait par la carte emount-bench, branchée en USB,
    l'objectif monté sur elle.

    --read            lit la configuration et l'affiche. Rien n'est écrit.
    --M1, --M2        la position à écrire. Une seule donnée : l'autre est relue dans l'objectif et gardée.
                      Avant d'écrire, l'outil affiche la configuration lue et celle qu'il va écrire, puis
                      demande une confirmation. Après l'écriture, il relit la configuration pour la vérifier.
                      Si elle est déjà celle demandée, rien n'est écrit.
    --yes             écrit sans demander de confirmation.
    --port PORT       le port série de la carte (défaut : /dev/ttyACM0 ; sous Windows, COM3 par exemple).
    --man, --help     cette page.

    Après une lecture ou une écriture : DÉBRANCHER PUIS REBRANCHER L'OBJECTIF (voir EFFETS).

CONDITIONS
    - L'objectif est un Samyang AF 135 F1.8 FE. La carte le reconnaît (Samyang, code LensType2 8) et refuse
      tout autre objectif (réponse « er nocap custom »), d'autres Samyang compris.
    - La carte est prête : la ligne « t » de sa console dit boot_state=ready. Sinon elle répond
      « er nolens » (pas d'objectif), « er busy boot » (démarrage en cours) ou « er fault ».
    - Après l'opération, l'objectif est débranché puis rebranché.

LE RISQUE
    Le format de ces commandes est établi sur le firmware 1.06 de l'objectif (lu dans son code). Sur une autre
    version, il n'est pas vérifié, et ni l'outil ni la carte ne lisent la version de l'objectif : l'opération
    se fait AUX RISQUES DE L'UTILISATEUR. L'écriture modifie la mémoire flash de l'objectif.

ÉTAT D'ORIGINE
    D'usine, la configuration vaut 0x10 : M1 = AF, M2 = APERTURE (AP). Pour y revenir :
        python tool_station.py --M1 AF --M2 AP

LES DEUX COMMANDES (canal de service 0x40 de l'objectif ; message de 19 octets : 0x40, MainCmd, SubCmd,
puis 16 octets de données)
    Chaque position est un quartet : 0 = APERTURE (AP), 1 = AF, 2 = MF. La configuration est un octet :
        configuration = (M1 << 4) | M2          M1 au quartet haut, M2 au quartet bas
    Lecture   : 0x40 'P' 0xFA, premier octet de données 0x00. L'objectif répond 0x40 'P' 0xFA et 16 octets de
                données ; la configuration est le 8e. Ses effets restent en RAM, sans rien écrire en flash :
                l'objectif passe en mode « JIG » (des drapeaux du commutateur posés, le drapeau « MTF » remis
                à 0) et les oublie à sa mise sous tension. Avec 0x53 pour premier octet de données (le mode
                « MTF »), la lecture changerait d'autres réponses de l'objectif : la carte la refuse.
    Écriture  : 0x40 'P' 0x38, premier octet de données 0x30 + configuration (M1 = MF, M2 = AF : 0x30 + 0x21
                = 0x51). L'objectif range la configuration en flash, et la prend aussi en RAM. Il répond l'écho,
                16 octets de données à zéro, même s'il a refusé la valeur : seule une relecture dit ce qui est
                rangé. Une position au-delà de 2 n'est jamais émise : la carte la refuse.
    La carte n'émet ces deux messages, et aucune autre commande de ce genre, qu'au Samyang AF 135.

PROCÉDURE MANUELLE (sans cet outil, à la console série de la carte)
    Ouvrir le port série de la carte (par exemple : screen /dev/ttyACM0 115200 ; la vitesse est sans effet,
    c'est un port USB). Chaque ligne tapée est une commande ; la carte répond une ligne.
    1. t                     doit contenir boot_state=ready.
    2. CUSTOM READ           répond « ok » puis 16 octets en hexadécimal ; le 8e est la configuration :
                             ok 00 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00   -> 10 : M1 = AF, M2 = AP
    3. CUSTOM WRITE <h><b>   h = M1, b = M2, un chiffre chacun (0 AP, 1 AF, 2 MF) ;
                             CUSTOM WRITE 12 : M1 = AF, M2 = MF. Répond « ok » et 16 octets à zéro.
    4. CUSTOM READ           vérifie : le 8e octet doit valoir 12.
    5. Débrancher puis rebrancher l'objectif.
    Réponses d'erreur : « er nocap custom » (pas un Samyang AF 135), « er nolens », « er busy boot »,
    « er fault » (carte pas prête), « er busy » (une commande en cours), « er link timeout » (l'objectif n'a pas
    répondu en 1 s : sa réponse peut encore arriver, et la carte refuse ensuite CUSTOM ; débrancher puis
    rebrancher l'objectif avant de recommencer), « er link desync » (CUSTOM refusé, rien n'est envoyé à
    l'objectif, depuis un « er link timeout », un « er link bus » ou un « er link aborted » de l'objectif resté
    branché : débrancher puis rebrancher l'objectif, puis recommencer), « er link framing » (une réponse trop
    courte : recommencer), « er link aborted » (l'objectif a été retiré, ou la carte a perdu sa télémétrie : sa
    réponse peut encore arriver, et la carte refuse ensuite CUSTOM ; s'il n'a pas été retiré, débrancher puis
    rebrancher l'objectif avant de recommencer), « er link bus » (l'envoi à l'objectif a échoué : rien n'est
    parti, ou la commande a pu partir, et une écriture être faite ; dans ce cas la carte refuse ensuite CUSTOM,
    « er link desync » : débrancher puis rebrancher l'objectif, puis relire), « er range … » (ligne mal écrite).

EFFETS
    L'écriture change la configuration en flash : elle survit à la mise hors tension. La lecture laisse des
    drapeaux en RAM. Débrancher puis rebrancher l'objectif le fait repartir de sa flash, sans eux, et la carte
    refait son initialisation avec lui.

VÉRIFIER M1 ET M2 AU PREMIER ESSAI
    « M1 = quartet haut » est lu dans le code de l'objectif (sa position « UP ») et dans les traces de la carte,
    pas encore vérifié sur un objectif. Au premier essai : écrire par exemple --M1 MF --M2 AP, rebrancher,
    mettre le commutateur sur M1 (en haut) et tourner la bague : elle doit faire la mise au point. Sur M2, elle
    doit régler l'ouverture. Si c'est l'inverse, M1 et M2 sont échangés : le signaler, et revenir à l'état
    d'origine (--M1 AF --M2 AP).

SORTIE
    0 : fait (ou rien à écrire) ; 1 : erreur, ou écriture non confirmée ; 2 : ligne de commande invalide.

DÉPENDANCE
    pyserial (pip install -r requirements.txt), pour ouvrir le port série.
"""

MANUAL_EN = """\
NAME
    tool_station.py - read and write the Custom switch configuration (M1, M2) of the Samyang AF 135 F1.8 FE

SYNOPSIS
    python tool_station.py --read [--port PORT]
    python tool_station.py [--M1 AF|MF|AP] [--M2 AF|MF|AP] [--yes] [--port PORT]
    python tool_station.py --man

DESCRIPTION
    The Samyang AF 135 F1.8 FE has a two-position switch, M1 (top) and M2 (bottom). What each position does
    is a configuration stored in the lens's flash memory:
        AF  autofocus;
        MF  manual focus with the ring;
        AP  the ring sets the aperture (APERTURE).
    Samyang's tool (Lens Station) sets it; this one does it through the emount-bench board, connected over USB,
    with the lens mounted on it.

    --read            reads the configuration and displays it. Nothing is written.
    --M1, --M2        the position to write. Only one given: the other is read back from the lens and kept.
                      Before writing, the tool displays the configuration read and the one it will write, then
                      asks for confirmation. After writing, it reads the configuration back to check it.
                      If it already is the requested one, nothing is written.
    --yes             writes without asking for confirmation.
    --port PORT       the board's serial port (default: /dev/ttyACM0; on Windows, COM3 for example).
    --man, --help     this page.

    After a read or a write: UNPLUG THEN REPLUG THE LENS (see EFFECTS).

CONDITIONS
    - The lens is a Samyang AF 135 F1.8 FE. The board recognizes it (Samyang, LensType2 code 8) and refuses
      any other lens (reply "er nocap custom"), other Samyangs included.
    - The board is ready: the "t" line of its console says boot_state=ready. Otherwise it replies
      "er nolens" (no lens), "er busy boot" (startup in progress) or "er fault".
    - After the operation, the lens is unplugged then replugged.

THE RISK
    The format of these commands is established on the lens's firmware 1.06 (read in its code). On another
    version it is not verified, and neither the tool nor the board reads the lens's version: the operation
    is AT THE USER'S OWN RISK. Writing modifies the lens's flash memory.

FACTORY STATE
    From the factory, the configuration is 0x10: M1 = AF, M2 = APERTURE (AP). To return to it:
        python tool_station.py --M1 AF --M2 AP

THE TWO COMMANDS (the lens's 0x40 service channel; 19-byte message: 0x40, MainCmd, SubCmd,
then 16 data bytes)
    Each position is a nibble: 0 = APERTURE (AP), 1 = AF, 2 = MF. The configuration is one byte:
        configuration = (M1 << 4) | M2          M1 in the high nibble, M2 in the low nibble
    Read      : 0x40 'P' 0xFA, first data byte 0x00. The lens replies 0x40 'P' 0xFA and 16 data bytes;
                the configuration is the 8th. Its effects stay in RAM, nothing is written to flash: the lens
                enters "JIG" mode (switch flags set, the "MTF" flag reset to 0) and forgets them at power-up.
                With 0x53 as first data byte ("MTF" mode), the read would change other replies of the lens:
                the board refuses it.
    Write     : 0x40 'P' 0x38, first data byte 0x30 + configuration (M1 = MF, M2 = AF: 0x30 + 0x21
                = 0x51). The lens stores the configuration in flash, and also takes it in RAM. It replies with
                the echo, 16 data bytes at zero, even if it refused the value: only a read-back tells what is
                stored. A position above 2 is never sent: the board refuses it.
    The board sends these two messages, and no other command of this kind, only to the Samyang AF 135.

MANUAL PROCEDURE (without this tool, at the board's serial console)
    Open the board's serial port (for example: screen /dev/ttyACM0 115200; the speed has no effect, it is a
    USB port). Each line typed is a command; the board replies with one line.
    1. t                     must contain boot_state=ready.
    2. CUSTOM READ           replies "ok" then 16 bytes in hexadecimal; the 8th is the configuration:
                             ok 00 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00   -> 10: M1 = AF, M2 = AP
    3. CUSTOM WRITE <h><b>   h = M1, b = M2, one digit each (0 AP, 1 AF, 2 MF);
                             CUSTOM WRITE 12: M1 = AF, M2 = MF. Replies "ok" and 16 zero bytes.
    4. CUSTOM READ           checks: the 8th byte must be 12.
    5. Unplug then replug the lens.
    Error replies: "er nocap custom" (not a Samyang AF 135), "er nolens", "er busy boot",
    "er fault" (board not ready), "er busy" (a command in progress), "er link timeout" (the lens did not
    reply within 1 s: its reply may still arrive, and the board then refuses CUSTOM; unplug then replug the
    lens before trying again), "er link desync" (CUSTOM refused, nothing is sent to the lens, since an
    "er link timeout", an "er link bus" or an "er link aborted" with the lens left plugged in: unplug then
    replug the lens, then try again), "er link framing" (a reply too short: try again), "er link aborted"
    (the lens was removed, or the board lost its telemetry: its reply may still arrive, and the board then
    refuses CUSTOM; if it was not removed, unplug then replug the lens before trying again), "er link bus"
    (sending to the lens failed: nothing went out, or the command may have gone out and a write been made;
    in that case the board then refuses CUSTOM, "er link desync": unplug then replug the lens, then read
    again), "er range …" (malformed line).

EFFECTS
    Writing changes the configuration in flash: it survives power-off. Reading leaves flags in RAM.
    Unplugging then replugging the lens makes it start again from its flash, without them, and the board
    redoes its initialization with it.

CHECKING M1 AND M2 ON THE FIRST TRY
    "M1 = high nibble" is read in the lens's code (its "UP" position) and in the board's traces, not yet
    verified on a lens. On the first try: write for example --M1 MF --M2 AP, replug, set the switch to M1
    (top) and turn the ring: it must focus. On M2, it must set the aperture. If it is the other way round,
    M1 and M2 are swapped: report it, and return to the factory state (--M1 AF --M2 AP).

EXIT STATUS
    0: done (or nothing to write); 1: error, or write not confirmed; 2: invalid command line.

DEPENDENCY
    pyserial (pip install -r requirements.txt), to open the serial port.
"""

# Every text the tool displays, one key, its English and French versions (test_tool_station.py requires both). Not
# translated: the board's lines and tokens (`CUSTOM READ`, `er nocap custom`…), protocol data, and argparse's own
# messages. %s: the inserted values, the same in both versions.
TEXTS = {
    "manual": {"en": MANUAL_EN, "fr": MANUAL_FR},
    "read": {"en": "configuration read     : %s\n", "fr": "configuration lue      : %s\n"},
    "to_write": {"en": "configuration to write : %s\n", "fr": "configuration à écrire : %s\n"},
    "read_back": {"en": "configuration read back: %s\n", "fr": "configuration relue    : %s\n"},
    "nothing": {"en": "already configured: nothing to write.\n", "fr": "déjà configuré : rien à écrire.\n"},
    "ask": {"en": "Write to the lens's flash? [y/N] ", "fr": "Écrire dans la flash de l'objectif ? [o/N] "},
    "aborted": {"en": "aborted: nothing is written.\n", "fr": "abandonné : rien n'est écrit.\n"},
    "replug": {"en": "Unplug then replug the lens.\n", "fr": "Débrancher puis rebrancher l'objectif.\n"},
    "error": {"en": "error: %s\n", "fr": "erreur : %s\n"},
    "no_reply": {"en": '"%s": no reply from the board', "fr": "« %s » : pas de réponse de la carte"},
    "reply": {"en": '"%s": %s', "fr": "« %s » : %s"},
    "unreadable": {"en": "the kept position is not readable (%s): give --M1 and --M2",
                   "fr": "la position gardée n'est pas lisible (%s) : donner --M1 et --M2"},
    "mismatch": {"en": "the configuration read back is not the one written",
                 "fr": "la configuration relue n'est pas celle écrite"},
    "position": {"en": 'AF, MF or AP, not "%s"', "fr": "AF, MF ou AP, pas « %s »"},
    "usage": {"en": "--read, or --M1 and/or --M2 (not both); --man for the manual page",
              "fr": "--read, ou --M1 et/ou --M2 (pas les deux) ; --man pour la page de manuel"},
}

# The answers that confirm a write, in the language of the question.
YES = {"en": ("y", "yes"), "fr": ("o", "oui", "y", "yes")}


def language(env):
    """The first non-empty of LC_ALL, LC_MESSAGES, LANG (POSIX precedence): French if it starts with fr, else English."""
    for name in ("LC_ALL", "LC_MESSAGES", "LANG"):
        if env.get(name):
            return "fr" if env[name].startswith("fr") else "en"
    return "en"


POSITIONS = {"AP": 0, "AF": 1, "MF": 2}
NAMES = {0: "AP", 1: "AF", 2: "MF"}


class Error(Exception):
    """A reply of the board that stops the tool."""
    # args: a TEXTS key, then its values; main() writes it in the user's language.


# The form of a reply to `CUSTOM` (PROTOCOL.md § 3.1; an upper-case command answers `ok …` or `er …`, § 3), the tool's
# only command. No other line is ever taken for the reply: neither a journal line (`* …`, under `LOG ON`) nor a line of
# the ESP32-C3 ROM, which arrives after the send when opening the port restarts the board.
REPLY = re.compile(r"(ok|er)( |$)")

# How long a request waits for its reply, skipped lines included: a board that sends `*` lines without a pause never
# lets `readline` return on a silence, so the deadline is counted on the clock, not on the port. The board answers
# `CUSTOM` within 1 s (`er link timeout`, PROTOCOL.md § 3.1); 3 s is also the `readline` timeout of the port
# (open_port()) and the deadline of the bench page.
TIMEOUT = 3.0


class Board:
    """The board's USB line: one line sent, one reply line (PROTOCOL.md § 1)."""

    def __init__(self, port, clock=time.monotonic):
        self.port = port
        self.clock = clock

    def request(self, line):
        self.port.reset_input_buffer()
        self.port.write((line + "\n").encode("ascii"))
        deadline = self.clock() + TIMEOUT
        while self.clock() < deadline:
            r = self.port.readline()
            if not r:
                break
            r = r.decode("ascii", "replace").strip()
            if REPLY.match(r):
                return r
        raise Error("no_reply", line)


def payload(line, reply):
    """The 16 bytes of "ok XX … XX" (PROTOCOL.md § 3.1)."""
    words = reply.split()
    if len(words) != 17 or words[0] != "ok":
        raise Error("reply", line, reply)
    try:
        return [int(m, 16) for m in words[1:]]
    except ValueError:
        raise Error("reply", line, reply)


def read_config(board):
    return payload("CUSTOM READ", board.request("CUSTOM READ"))[7]


def write_config(board, cfg):
    line = "CUSTOM WRITE %d%d" % (cfg >> 4, cfg & 0x0F)
    payload(line, board.request(line))


def describe(cfg):
    def name(q):
        return NAMES.get(q, "?%d" % q)
    return "M1=%s M2=%s (0x%02X)" % (name(cfg >> 4), name(cfg & 0x0F), cfg)


def parse_args(argv, lang):
    def position(v):
        v = v.upper()
        if v not in POSITIONS:
            raise argparse.ArgumentTypeError(TEXTS["position"][lang] % v)
        return v
    p = argparse.ArgumentParser(prog="tool_station.py", description=TEXTS["manual"][lang],
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--M1", type=position, metavar="AF|MF|AP")
    p.add_argument("--M2", type=position, metavar="AF|MF|AP")
    p.add_argument("--read", action="store_true")
    p.add_argument("--yes", action="store_true")
    p.add_argument("--port", default="/dev/ttyACM0")
    p.add_argument("--man", action="store_true")
    a = p.parse_args(argv)
    if not a.man and a.read == bool(a.M1 or a.M2):
        p.error(TEXTS["usage"][lang])
    return a


def open_port(name):
    import serial   # pyserial, needed only for a real port
    return serial.Serial(name, 115200, timeout=3)


def main(argv=None, port=None, ask=input, out=sys.stdout, env=None):
    lang = language(os.environ if env is None else env)

    def say(key, *values):
        out.write(TEXTS[key][lang] % values)
    a = parse_args(sys.argv[1:] if argv is None else argv, lang)
    if a.man:
        say("manual")
        return 0
    board = Board(port if port is not None else open_port(a.port))
    current = None
    try:
        current = read_config(board)
        say("read", describe(current))
        if a.read:
            say("replug")
            return 0
        m1 = POSITIONS[a.M1] if a.M1 else current >> 4
        m2 = POSITIONS[a.M2] if a.M2 else current & 0x0F
        if m1 > 2 or m2 > 2:
            raise Error("unreadable", describe(current))
        cfg = m1 << 4 | m2
        if cfg == current:
            say("nothing")
            say("replug")
            return 0
        say("to_write", describe(cfg))
        if not a.yes and ask(TEXTS["ask"][lang]).strip().lower() not in YES[lang]:
            say("aborted")
            say("replug")
            return 1
        write_config(board, cfg)
        readback = read_config(board)
        say("read_back", describe(readback))
        if readback != cfg:
            raise Error("mismatch")
        say("replug")
        return 0
    except Error as e:
        say("error", TEXTS[e.args[0]][lang] % e.args[1:])
        if current is not None:         # the lens has received at least the read
            say("replug")
        return 1


if __name__ == "__main__":
    sys.exit(main())
