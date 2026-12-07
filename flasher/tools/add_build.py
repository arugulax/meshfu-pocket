#!/usr/bin/env python3
"""Publish a compiled MeshFu Pocket build on the web flasher.

    python3 flasher/tools/add_build.py <device> <pio build folder> <version>
    e.g.  python3 flasher/tools/add_build.py x4pro .pio/build/x4pro 2026.12.07-3e276c4

Copies firmware.factory.bin (full image, written at 0x0) and firmware.bin (the program, written at
0x10000) into flasher/firmware/<device>/<version>/, and records in flasher/builds.json their sha256
(the page refuses a download that differs), the sha256 of the partition table (Update is offered
only to a reader that already has that layout) and the version the program reports.
"""
import hashlib
import json
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FLASHER = os.path.dirname(HERE)


def sha(b):
    return hashlib.sha256(b).hexdigest()


def table_hash(factory):
    pt = factory[0x8000:0x8000 + 0xC00]
    n = 0
    while pt[n * 32:n * 32 + 2] == b"\xaa\x50":
        n += 1
    if not n:
        raise SystemExit("no partition table at 0x8000 in the factory image")
    return sha(pt[:n * 32])


def app_desc(app):
    if app[0] != 0xE9 or struct.unpack("<I", app[0x20:0x24])[0] != 0xABCD5432:
        raise SystemExit("firmware.bin does not start with an ESP app image")
    d = app[0x20:]
    s = lambda a, b: d[a:b].split(b"\0")[0].decode(errors="replace")
    return {"version": s(16, 48), "project": s(48, 80), "built": s(96, 112) + " " + s(80, 96)}


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    device, build, version = sys.argv[1:]
    devices = json.load(open(os.path.join(FLASHER, "devices.json")))
    if device not in devices or device.startswith("_"):
        raise SystemExit("unknown device %r (devices.json has: %s)" % (device, ", ".join(k for k in devices if not k.startswith("_"))))
    factory = open(os.path.join(build, "firmware.factory.bin"), "rb").read()
    app = open(os.path.join(build, "firmware.bin"), "rb").read()
    if factory[0x10000:0x10000 + len(app)] != app:
        raise SystemExit("firmware.bin is not the program inside firmware.factory.bin: are they from the same build?")
    desc = app_desc(app)
    out = os.path.join(FLASHER, "firmware", device, version)
    os.makedirs(out, exist_ok=True)
    names = {"factory": "meshfu-pocket-%s-%s.factory.bin" % (device, version), "app": "meshfu-pocket-%s-%s.bin" % (device, version)}
    for kind, data in (("factory", factory), ("app", app)):
        with open(os.path.join(out, names[kind]), "wb") as f:
            f.write(data)
    path = os.path.join(FLASHER, "builds.json")
    try:
        builds = json.load(open(path))
    except (OSError, ValueError):
        builds = {"builds": {}}
    builds["builds"][device] = {
        "version": version,
        "factory": {"file": "firmware/%s/%s/%s" % (device, version, names["factory"]), "sha256": sha(factory), "size": len(factory)},
        "app": {"file": "firmware/%s/%s/%s" % (device, version, names["app"]), "sha256": sha(app), "size": len(app)},
        "partitionTable": table_hash(factory),
        "reports": desc,
    }
    with open(path + ".new", "w") as f:
        json.dump(builds, f, indent=1, sort_keys=True)
        f.write("\n")
    os.replace(path + ".new", path)
    print("%s %s: factory %d bytes, app %d bytes, program reports %r" % (device, version, len(factory), len(app), desc["version"]))


if __name__ == "__main__":
    main()
