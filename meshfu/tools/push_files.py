#!/usr/bin/env python3
"""Copy files onto the reader's SD card over the USB cable (development).

Usage (on the host the reader is plugged into, with pyserial):
    python push_files.py <port> <remote-folder> <file> [<file> ...] [--log <logfile>]

remote-folder must start with /Library/ (the firmware refuses anything else).
Each file is sent with CMD:PUT in 4 KB blocks, each block acknowledged, and
checked with a CRC32 at the end. Needs a development build with
the MESHFU_SERIAL_UPLOAD flag (release images leave it out). The reader must be awake (not in deep sleep).

Stops any serial_log.py logger on the port first; with --log, starts one again.
"""

import os
import subprocess
import sys
import time
import zlib

LOGGER = os.path.expanduser("~/xteink-fw/serial_log.py")
BLOCK = 4096


def stop_loggers():
    out = subprocess.run(["ps", "-C", "python", "-C", "python3", "-o", "pid=,args="],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        if "serial_log.py" in line:
            pid = line.strip().split(" ", 1)[0]
            subprocess.run(["kill", pid])
    time.sleep(1.0)


def read_reply(s, timeout):
    """Next line from the reader that is a protocol reply (log lines skipped)."""
    end = time.time() + timeout
    buf = b""
    while time.time() < end:
        chunk = s.read(1)
        if not chunk:
            continue
        if chunk != b"\n":
            buf += chunk
            continue
        line = buf.decode("utf-8", "replace").strip()
        buf = b""
        if line == "K" or line.startswith("PUT_"):
            return line
    return ""


def push(s, local, remote):
    with open(local, "rb") as f:
        data = f.read()
    crc = zlib.crc32(data) & 0xFFFFFFFF
    s.reset_input_buffer()
    s.write(("CMD:PUT %d %08x %s\n" % (len(data), crc, remote)).encode("utf-8"))
    s.flush()
    reply = read_reply(s, 10)
    if reply != "PUT_READY":
        return "no PUT_READY (" + (reply or "no answer") + ")"
    sent = 0
    start = time.time()
    while sent < len(data):
        block = data[sent:sent + BLOCK]
        s.write(block)
        s.flush()
        reply = read_reply(s, 10)
        if reply != "K":
            return "block at %d: %s" % (sent, reply or "no answer")
        sent += len(block)
    reply = read_reply(s, 15)
    secs = max(0.001, time.time() - start)
    if reply != "PUT_OK %08x" % crc:
        return "end: " + (reply or "no answer")
    return "ok %d KB in %.1f s (%d KB/s)" % (len(data) // 1024, secs, len(data) / 1024 / secs)


def main():
    args = sys.argv[1:]
    logfile = None
    if "--log" in args:
        i = args.index("--log")
        if i + 1 < len(args):
            logfile = args[i + 1]
            del args[i:i + 2]
    if len(args) < 3:
        print(__doc__)
        return
    port, folder, files = args[0], args[1].rstrip("/"), args[2:]
    if not folder.startswith("/Library"):
        print("remote folder must start with /Library/")
        return
    import serial
    stop_loggers()
    s = serial.Serial(port, 115200, timeout=0.2)
    try:
        for local in files:
            remote = folder + "/" + os.path.basename(local)
            print(os.path.basename(local), "->", push(s, local, remote), flush=True)
    finally:
        s.close()
    if logfile:
        time.sleep(1.0)
        with open(os.devnull, "rb") as nul_in, open(os.devnull, "wb") as nul_out:
            subprocess.Popen([sys.executable, LOGGER, logfile, "86400", port],
                             stdin=nul_in, stdout=nul_out, stderr=nul_out, start_new_session=True)
        print("logger started:", logfile)


if __name__ == "__main__":
    main()
