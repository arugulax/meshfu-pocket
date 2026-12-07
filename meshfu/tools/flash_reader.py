#!/usr/bin/env python3
"""Flash a MeshFu Pocket app image to a reader, with an on-screen notice.

Usage (on the host the reader is plugged into, with the esptool venv):
    python flash_reader.py <chip> <port> <firmware.bin> [logfile]

chip: esp32c3 (X3) or esp32s3 (X4 Pro). port: the /dev/serial/by-id path.

Steps:
1. Stop any serial_log.py logger that holds the port.
2. Send CMD:FLASHING. The firmware stops Bluetooth and shows
   "Updating firmware, keep the cable in"; the e-ink keeps that message
   while the chip is in download mode. Older firmware ignores the command,
   so after a short wait the flash goes ahead anyway.
3. Write the image at 0x10000 with esptool (write verified by esptool).
4. If a logfile is given, start serial_log.py again on that file.
"""

import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
VENV_BIN = os.path.dirname(sys.executable)
LOGGER = os.path.expanduser("~/xteink-fw/serial_log.py")
LOG_SECONDS = "86400"
READY_WAIT_S = 8.0


def stop_loggers():
    out = subprocess.run(["ps", "-C", "python", "-C", "python3", "-o", "pid=,args="],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        if "serial_log.py" not in line:
            continue
        pid = line.strip().split(" ", 1)[0]
        print("stopping logger", pid)
        subprocess.run(["kill", pid])
    time.sleep(1.0)


def announce(port):
    try:
        import serial
    except ImportError:
        print("pyserial missing: no on-screen notice")
        return False
    try:
        s = serial.Serial(port, 115200, timeout=0.2)
    except Exception as e:
        print("could not open port for notice:", e)
        return False
    ready = False
    try:
        s.reset_input_buffer()
        s.write(b"CMD:FLASHING\n")
        s.flush()
        start = time.time()
        buf = b""
        while time.time() - start < READY_WAIT_S:
            buf += s.read(256)
            if b"FLASHING_READY" in buf:
                ready = True
                break
            if len(buf) > 8192:
                buf = buf[-256:]
    finally:
        s.close()
    if ready:
        print("reader shows the update notice")
    else:
        print("no answer (asleep or older firmware): flashing without notice")
    return ready


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    chip, port, image = sys.argv[1], sys.argv[2], sys.argv[3]
    logfile = sys.argv[4] if len(sys.argv) > 4 else None
    if not os.path.exists(port):
        print("port not found (reader asleep? press power):", port)
        return 1
    if not os.path.isfile(image):
        print("image not found:", image)
        return 1
    stop_loggers()
    announce(port)
    time.sleep(0.5)
    esptool = os.path.join(VENV_BIN, "esptool")
    rc = subprocess.run([esptool, "--chip", chip, "-p", port, "write-flash", "0x10000", image]).returncode
    print("esptool exit code", rc)
    if logfile:
        time.sleep(2.0)
        with open(os.devnull, "rb") as nul_in, open(os.devnull, "wb") as nul_out:
            subprocess.Popen([sys.executable, LOGGER, logfile, LOG_SECONDS, port],
                             stdin=nul_in, stdout=nul_out, stderr=nul_out, start_new_session=True)
        print("logger started:", logfile)
    return rc


if __name__ == "__main__":
    main()
