#!/usr/bin/env python3
"""Reject the flash_args images that overlap the NVS partition of the built table, the one that holds the marks.

Usage: python3 nvs_guard.py <flash_args> <partition-table.bin>; run by build.sh on every build. nvs_flash_init
(components/store/store.c) opens the partition by its name, `nvs`. Image paths are relative to flash_args, as
esptool reads them. The range is read from the binary table that is flashed, never written here: a changed table
or bootloader would otherwise erase the marks silently. This checks address overlap, not the compatibility of a
partition migration.

ESP-IDF binary table: 32-byte entries AA 50, type, subtype, offset and size (little-endian u32), name (16 bytes,
zero-padded), flags; an EB EB row carries the MD5; the table ends at the first FF FF.

Exit status: 0 for no overlap; 1 for an overlapping entry (one line each) or a table without exactly one nvs
partition; 2 for invalid usage. Parsing and I/O errors raise exceptions.
"""
import os
import struct
import sys


def nvs(table):
    found = []
    for i in range(0, len(table) - 31, 32):
        e = table[i:i + 32]
        if e[:2] == b"\xaa\x50":
            address, size = struct.unpack_from("<II", e, 4)
            if e[12:28].rstrip(b"\0") == b"nvs":
                found.append((address, size))
        elif e[:2] == b"\xff\xff":
            break
        elif e[:2] != b"\xeb\xeb":
            sys.exit("NVS guard: unreadable partition table, unknown entry at byte %d" % i)
    if len(found) != 1:
        sys.exit("NVS guard: the partition table holds %d `nvs` partitions, one is required" % len(found))
    return found[0]


def main(argv):
    if len(argv) != 2:
        print("usage: python3 nvs_guard.py <flash_args> <partition-table.bin>", file=sys.stderr)
        return 2
    flash_args, table_path = argv
    with open(table_path, "rb") as f:
        start, size = nvs(f.read())
    end = start + size
    base_dir = os.path.dirname(os.path.abspath(flash_args))
    with open(flash_args) as f:
        entries = [l.split() for l in f.read().split("\n")[1:] if l.strip()]
    faults = 0
    for address, bin_path in entries:
        a = int(address, 0)
        b = a + os.path.getsize(os.path.join(base_dir, bin_path))
        if a < end and start < b:
            print("NVS guard: %s writes 0x%x-0x%x, over the nvs partition 0x%x-0x%x: the mark would be erased"
                  % (bin_path, a, b, start, end), file=sys.stderr)
            faults += 1
    if faults:
        return 1
    print("NVS guard: %d flash_args entries, none over the nvs partition 0x%x-0x%x"
          % (len(entries), start, end))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
