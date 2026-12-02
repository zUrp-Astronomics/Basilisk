#!/usr/bin/env python3
"""Write the ESP Web Tools manifest of a release: python3 manifest.py <version> <image> > manifest.json.

Run by the `release` job of .github/workflows/firmware.yml. <version> is the published version, the tag without
its "v" (no prefix is stripped here); <image> is the path of the merged image, relative to the manifest. Flashing
this image at offset zero resets the NVS, hence the marks.
"""
import json
import sys


def main(argv):
    if len(argv) != 2:
        print("usage: python3 manifest.py <version> <image> > manifest.json", file=sys.stderr)
        return 2
    version, image = argv
    m = {
        "name": "Basilisk",
        "version": version,
        "new_install_prompt_erase": True,
        "builds": [{"chipFamily": "ESP32-C3", "parts": [{"path": image, "offset": 0}]}],
    }
    json.dump(m, sys.stdout, indent=2)
    sys.stdout.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
