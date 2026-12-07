"""Log the reader's USB serial output to a file, reconnecting if the port drops.

Usage: python serial_log.py <logfile> <seconds> [port]
Needs pyserial (installed with esptool).
"""

import os
import sys
import time

import serial

import glob

# the first Espressif USB serial port, unless one is given
DEFAULT_PORT = (sorted(glob.glob("/dev/serial/by-id/usb-Espressif_*")) or ["/dev/ttyACM0"])[0]

log_path = sys.argv[1]
seconds = float(sys.argv[2])
port = sys.argv[3] if len(sys.argv) > 3 else DEFAULT_PORT

out = open(log_path, "a", buffering=1)
end = time.time() + seconds
conn = None
while time.time() < end:
    if conn is None:
        if not os.path.exists(port):
            time.sleep(0.5)
            continue
        try:
            conn = serial.Serial(port, 115200, timeout=0.5)
            out.write("--- port open %s\n" % time.strftime("%H:%M:%S"))
        except Exception as exc:
            out.write("--- open failed %s: %s\n" % (time.strftime("%H:%M:%S"), exc))
            time.sleep(1)
            continue
    try:
        data = conn.readline()
    except Exception as exc:
        out.write("--- port lost %s: %s\n" % (time.strftime("%H:%M:%S"), exc))
        conn = None
        continue
    if data:
        out.write(time.strftime("%H:%M:%S ") + data.decode("utf-8", "replace"))
out.write("--- logger stopped %s\n" % time.strftime("%H:%M:%S"))
