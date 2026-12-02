#!/usr/bin/env python3
"""The test of the firmware's release tooling: the NVS guard (4_Firmware/nvs_guard.py) and the manifest
(4_Firmware/manifest.py), run as build.sh and the `release` job call them, in subprocesses. Run by 4_Firmware/run.sh.

Usage: python3 test_release.py <manifest.py> <nvs_guard.py>

The guard is run on a binary partition table written here, in the ESP-IDF format, with the addresses of
partitions_singleapp_large.csv of ESP-IDF 5.3.2 (sdkconfig.defaults) copied by hand: nvs at 0x9000 (0x6000),
phy_init at 0xf000 (0x1000), factory at 0x10000 (1500 KB). The flash_args entries are those of the build (0x0
bootloader, 0x8000 table, 0x10000 application), then faulty copies, each an entry that overlaps the NVS, and its
edges, which do not overlap it; then a table whose NVS is grown to 0x8000, to prove that its size is read from the
table, and a wrong number of arguments (0, 1, 3). The manifest is compared, byte for byte, with an expected value
written by hand from the org's standard for releases, the contract with the product page that installs the firmware
(file names `<product>_<version>_<target>`, ESP Web Tools manifest).
Exits with 0 if everything passes, 1 otherwise. Nothing is written into the repository (a temporary directory).
"""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile

FAILURES = 0


def check(ok, what, got):
    """got: what the script returned, printed on failure only."""
    global FAILURES
    print("   %s: %s" % ("ok" if ok else "FAILURE", what))
    if not ok:
        print("      got: %r" % (got,))
        FAILURES += 1


def play(script, *args):
    p = subprocess.run([sys.executable, script, *args], capture_output=True, text=True)
    return p.returncode, p.stdout, p.stderr


def entry(type_, subtype, address, size, name):
    return b"\xaa\x50" + struct.pack("<BBII", type_, subtype, address, size) + name.ljust(16, b"\0") + b"\0" * 4


def table(*entries):
    body = b"".join(entries)
    return (body + b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(body).digest()).ljust(0xC00, b"\xff")


TABLE = table(entry(1, 2, 0x9000, 0x6000, b"nvs"),
              entry(1, 1, 0xF000, 0x1000, b"phy_init"),
              entry(0, 0, 0x10000, 0x177000, b"factory"))
HEAD = "--flash_mode dio --flash_freq 80m --flash_size 4MB"


def guard(script, base_dir, cases, tables=TABLE):
    """cases: [(address, file size)]; returns (code, stdout, stderr) of the guard on this flash_args."""
    d = tempfile.mkdtemp(dir=base_dir)
    lines = [HEAD]
    for i, (address, size) in enumerate(cases):
        with open(os.path.join(d, "f%d.bin" % i), "wb") as f:
            f.write(b"\x5a" * size)
        lines.append("0x%x f%d.bin" % (address, i))
    with open(os.path.join(d, "flash_args"), "w") as f:
        f.write("\n".join(lines) + "\n")
    with open(os.path.join(d, "partition-table.bin"), "wb") as f:
        f.write(tables)
    return play(script, os.path.join(d, "flash_args"), os.path.join(d, "partition-table.bin"))


def test_guard(script):
    print("== the NVS guard (nvs_guard.py)")
    with tempfile.TemporaryDirectory() as base_dir:
        real = [(0x0, 0x5000), (0x8000, 0xC00), (0x10000, 0xC0000)]
        c, out, err = guard(script, base_dir, real)
        check(c == 0 and out == "NVS guard: 3 flash_args entries, "
                                  "none over the nvs partition 0x9000-0xf000\n",
                "the build's entries pass, and the range read is 0x9000-0xf000", (c, out, err))

        edges = [(0x8000, 0x1000), (0xF000, 0x1000)]
        c, out, err = guard(script, base_dir, edges)
        check(c == 0, "an entry that ends at 0x9000 and one that starts at 0xf000 pass", (c, err))

        faulty = [
            ("the partition table overflowing the NVS by one byte",
             [(0x0, 0x5000), (0x8000, 0x1001), (0x10000, 0xC0000)],
             "f1.bin writes 0x8000-0x9001, over the nvs partition 0x9000-0xf000"),
            ("an entry whose last byte is the last of the NVS", [(0xE000, 0x1000)],
             "f0.bin writes 0xe000-0xf000, over the nvs partition 0x9000-0xf000"),
            ("an entry that starts at the last byte of the NVS", [(0xEFFF, 0x10)],
             "f0.bin writes 0xefff-0xf00f, over the nvs partition 0x9000-0xf000"),
            ("an entry inside the NVS", [(0xA000, 0x100)],
             "f0.bin writes 0xa000-0xa100, over the nvs partition 0x9000-0xf000"),
            ("a bootloader that covers the whole NVS", [(0x0, 0x10000)],
             "f0.bin writes 0x0-0x10000, over the nvs partition 0x9000-0xf000"),
        ]
        for what, cases, expected in faulty:
            c, out, err = guard(script, base_dir, cases)
            check(c == 1 and expected in err and out == "", "refused: %s" % what, (c, err))

        c, out, err = guard(script, base_dir, [(0x0, 0x5000), (0x9000, 0x10), (0xA000, 0x10)])
        check(c == 1 and err.count("over the nvs partition") == 2, "two faulty entries, two lines", (c, err))

        moved = table(entry(1, 2, 0x9000, 0x6000, b"other"), entry(1, 2, 0x20000, 0x6000, b"nvs"),
                      entry(0, 0, 0x10000, 0x10000, b"factory"))
        c, out, err = guard(script, base_dir, real, moved)
        check(c == 1 and err == "NVS guard: f2.bin writes 0x10000-0xd0000, "
                                  "over the nvs partition 0x20000-0x26000: the mark would be erased\n",
                "the NVS is read from the table, by its name: moved to 0x20000 (another NVS data partition, "
                "`other`, at 0x9000), the application overlaps it", (c, err))

        for what, t in [("without an nvs partition", table(entry(0, 0, 0x10000, 0x177000, b"factory"))),
                        ("with two nvs partitions", table(entry(1, 2, 0x9000, 0x6000, b"nvs"),
                                                          entry(1, 2, 0x200000, 0x6000, b"nvs")))]:
            c, out, err = guard(script, base_dir, real, t)
            check(c == 1 and "one is required" in err, "refused: a table %s" % what, (c, err))

        c, out, err = guard(script, base_dir, real, b"\x00" * 0xC00)
        check(c == 1 and "unreadable partition table" in err, "refused: an unreadable table", (c, err))

        enlarged = table(entry(1, 2, 0x9000, 0x8000, b"nvs"), entry(0, 0, 0x20000, 0x10000, b"factory"))
        c, out, err = guard(script, base_dir, [(0xF000, 0x1000)], enlarged)
        check(c == 1 and err == "NVS guard: f0.bin writes 0xf000-0x10000, "
                                  "over the nvs partition 0x9000-0x11000: the mark would be erased\n",
                "the NVS size is read from the table: grown to 0x8000, an entry that only overlaps the "
                "added part (0xf000-0x11000) is refused", (c, err))

        for args in [(), ("flash_args",), ("flash_args", "partition-table.bin", "extra")]:
            c, out, err = play(script, *args)
            check(c == 2 and out == "" and err == "usage: python3 nvs_guard.py <flash_args> <partition-table.bin>\n",
                    "%d arguments: refused with 2, the usage on stderr" % len(args), (c, out, err))


EXPECTED = """{
  "name": "Basilisk",
  "version": "1.0.1",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32-C3",
      "parts": [
        {
          "path": "basilisk_1.0.1_esp32c3.bin",
          "offset": 0
        }
      ]
    }
  ]
}
"""


def test_manifest(script):
    print("== the manifest (manifest.py)")
    c, out, err = play(script, "1.0.1", "basilisk_1.0.1_esp32c3.bin")
    check(c == 0 and out == EXPECTED and err == "", "tag v1.0.1: the expected manifest, byte for byte", (c, out))
    for args in [(), ("1.0.1",), ("1.0.1", "basilisk_1.0.1_esp32c3.bin", "extra")]:
        c, out, err = play(script, *args)
        check(c == 2 and out == "" and err.startswith("usage"),
                "%d arguments: refused with 2, nothing on stdout" % len(args), (c, out, err))


def main(argv):
    if len(argv) != 2:
        print("usage: python3 test_release.py <manifest.py> <nvs_guard.py>", file=sys.stderr)
        return 2
    test_guard(argv[1])
    test_manifest(argv[0])
    print("%s" % ("FAILURE: %d checks" % FAILURES if FAILURES else "   all pass"))
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
