#!/usr/bin/env python3
"""The test of the v1.0 board's pin map: the code (components/phy/pins.h), the signal tables of 7_Docs/MANUAL.md and
7_Docs/MANUAL.fr.md and the board's netlist (FlyingProbeTesting.json, in the Gerber archive of 1_Board/) against one
hand-written table. Each copy is compared with the table, never with another copy. Run by 4_Firmware/run.sh.

Usage: python3 test_pins.py <pins.h> <MANUAL.md> <MANUAL.fr.md> <Gerber zip>

Each source is then replaced in turn by a copy with one fact changed, which the comparison must refuse.
Exits with 0 if everything passes, 1 otherwise. Nothing is written.
"""
import json
import re
import sys
import zipfile

# GPIO: symbol of pins.h, signal of the manual's table, pad of U4, net of the netlist. Written from the schematic
# (1_Board/Basilisk-v1.0_1-Schematics.pdf), whose symbol of U4 gives pad and GPIO; its U0RXD and U0TXD, pads 27 and 28,
# are GPIO20 and GPIO21 (0_Datasheets/esp32-c3_datasheet_en.pdf). GPIO18 and 19 go to USB Serial/JTAG, which pins.h does
# not define. NET_1 and NET_2 are the netlist's own names for the rails' FAULT# lines.
WIRING = {
    0: ("PIN_LENS_DETECT", "XDETECT", 4, "XDETECT"),
    1: ("PIN_LENS_TXD", "TXD", 5, "TXD"),
    2: ("PIN_LENS_RXD", "RXD", 6, "RXD"),
    3: ("PIN_LENS_CS", "LENS_CS", 8, "LENS_CS"),
    4: ("PIN_BODY_VD", "VD", 9, "BODY_VD"),
    5: ("PIN_BODY_CS", "BODY_CS", 10, "BODY_CS"),
    6: ("PIN_FAULT_MOTOR", "FAULT_MOTOR", 12, "NET_1"),
    7: ("PIN_EN_MOTOR", "EN_MOTOR", 13, "EN_MOTOR"),
    8: ("PIN_EN_LOGIC", "EN_LOGIC", 14, "EN_LOGIC"),
    9: ("PIN_FAULT_LOGIC", "FAULT_LOGIC", 15, "NET_2"),
    10: ("PIN_LED", "LED", 16, "LED"),
    18: (None, "USB", 25, "USB_-"),
    19: (None, "USB", 26, "USB_+"),
    20: ("PIN_SHT_SCL", "SCL", 27, "SCL"),
    21: ("PIN_SHT_SDA", "SDA", 28, "SDA"),
}
# What pins.h says at the far end of these lines: the FAULT# and /EN pins of the rail switches U2 (motor) and U3 (logic),
# the series resistors R14 and R15 of TXD and RXD, which end on mount contacts 8 and 7 under a net the netlist numbers.
FAR_END = {"U2_3": "NET_1", "U2_4": "EN_MOTOR", "U3_3": "NET_2", "U3_4": "EN_LOGIC", "R14_1": "TXD", "R15_1": "RXD"}
SAME_NET = (("P8_1", "R14_2"), ("P7_1", "R15_2"))


def pins_errors(text):
    got = {name: int(gpio) for name, gpio in re.findall(r"^#define\s+(PIN_\w+)\s+GPIO_NUM_(\d+)\b", text, re.M)}
    want = {w[0]: gpio for gpio, w in WIRING.items() if w[0]}
    return ["pins.h: %s" % d for d in differences(got, want)]


def manual_errors(name, text):
    """The rows of the only `| GPIO | Signal |` table: `| 1 / 2 | TXD / RXD |`, or one signal for all its GPIOs."""
    parts = re.split(r"^\| GPIO \| Signal \|\n\|---\|---\|\n", text, flags=re.M)
    if len(parts) != 2:
        return ["%s: %d signal tables, 1 expected" % (name, len(parts) - 1)]
    got = {}
    for gpios, signals in re.findall(r"^\| ([^|]*?) \| ([^|]*?) \|\n", re.match(r"(?:\|.*\n)*", parts[1]).group(0), re.M):
        gpios, signals = gpios.split(" / "), signals.split(" / ")
        signals = signals * len(gpios) if len(signals) == 1 else signals
        if len(signals) != len(gpios):
            return ["%s: row %s has %d signals" % (name, gpios, len(signals))]
        got.update({int(g): s for g, s in zip(gpios, signals)})
    return ["%s: %s" % (name, d) for d in differences(got, {gpio: w[1] for gpio, w in WIRING.items()})]


def netlist_errors(nets):
    """nets: pad name (`U4_12`) -> net name, the netlist's rows."""
    errors = ["netlist: U4 pad %d of GPIO%d on %r, %r expected" % (w[2], gpio, nets.get("U4_%d" % w[2]), w[3])
              for gpio, w in WIRING.items() if nets.get("U4_%d" % w[2]) != w[3]]
    errors += ["netlist: %s on %r, %r expected" % (pad, nets.get(pad), net) for pad, net in FAR_END.items() if nets.get(pad) != net]
    errors += ["netlist: %s on %r, %s on %r" % (a, nets.get(a), b, nets.get(b)) for a, b in SAME_NET
               if a not in nets or nets[a] != nets.get(b)]
    return errors


def differences(got, want):
    return ["%r is %r, %r expected" % (k, got.get(k), want.get(k)) for k in sorted(set(got) | set(want), key=str) if got.get(k) != want.get(k)]


def read_nets(path):
    with zipfile.ZipFile(path) as z:
        pins = json.loads(z.read("FlyingProbeTesting.json"))["pins"]
    name, net = pins["fields"].index("PIN_NAME"), pins["fields"].index("NET_NAME")
    return {row[name]: row[net] for row in pins["rows"]}


def changed(text, before, after):
    """text with `before`, which must appear exactly once, replaced: a stale anchor fails instead of proving nothing."""
    if text.count(before) != 1:
        raise SystemExit("FAILURE: %r appears %d times, 1 expected" % (before, text.count(before)))
    return text.replace(before, after)


def main():
    if len(sys.argv) != 5:
        print("usage: test_pins.py <pins.h> <MANUAL.md> <MANUAL.fr.md> <Gerber zip>", file=sys.stderr)
        return 2
    texts = [open(p, encoding="utf-8").read() for p in sys.argv[1:4]]
    pins, en, fr = texts
    nets = read_nets(sys.argv[4])
    failures = 0

    for what, errors in (("pins.h", pins_errors(pins)), ("MANUAL.md", manual_errors("MANUAL.md", en)),
                         ("MANUAL.fr.md", manual_errors("MANUAL.fr.md", fr)), ("the netlist", netlist_errors(nets))):
        print("   %s: %s" % ("FAILURE" if errors else "ok", what))
        for e in errors:
            print("      %s" % e)
        failures += bool(errors)

    faulty = [
        ("pins.h, a pin moved", pins_errors(changed(pins, "PIN_LED         GPIO_NUM_10", "PIN_LED         GPIO_NUM_11"))),
        ("pins.h, a pin renamed", pins_errors(changed(pins, "PIN_LENS_CS ", "PIN_LENS_SEL "))),
        ("MANUAL.md, a pin moved", manual_errors("MANUAL.md", changed(en, "| 10 | LED |", "| 11 | LED |"))),
        ("MANUAL.md, two signals swapped", manual_errors("MANUAL.md", changed(en, "| TXD / RXD |", "| RXD / TXD |"))),
        ("MANUAL.md, a row lost", manual_errors("MANUAL.md", changed(en, "| 4 | VD |\n", ""))),
        ("MANUAL.md, no table", manual_errors("MANUAL.md", changed(en, "| GPIO | Signal |", "| Pin | Signal |"))),
        ("MANUAL.fr.md, a pin moved", manual_errors("MANUAL.fr.md", changed(fr, "| 10 | LED |", "| 11 | LED |"))),
        ("the netlist, a pad on another net", netlist_errors({**nets, "U4_16": "SCL"})),
        ("the netlist, a pad lost", netlist_errors({k: v for k, v in nets.items() if k != "U4_27"})),
        ("the netlist, FAULT# of U3 elsewhere", netlist_errors({**nets, "U3_3": "NET_1"})),
        ("the netlist, a contact off its resistor", netlist_errors({**nets, "P7_1": "GND"})),
    ]
    for what, errors in faulty:
        print("   %s: faulty copy, %s" % ("ok" if errors else "FAILURE", what))
        failures += not errors
    print("   all pass" if not failures else "   %d failure(s)" % failures)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
