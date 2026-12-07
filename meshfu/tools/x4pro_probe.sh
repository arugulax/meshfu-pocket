#!/bin/bash
# Read-only probe for an Xteink X4 Pro on USB (Linux).
# Writes nothing to the device. Safe on stock firmware.
# Usage: bash x4pro_probe.sh
# Needs esptool for step 3 (pip install esptool, or pipx install esptool).

echo "=== 1. USB devices (vendor:product name) ==="
found_espressif=0
for d in /sys/bus/usb/devices/*; do
  if [ -f "$d/idVendor" ]; then
    vid=$(cat "$d/idVendor" 2>/dev/null)
    pid=$(cat "$d/idProduct" 2>/dev/null)
    prod=$(cat "$d/product" 2>/dev/null)
    echo "  $(basename "$d")  $vid:$pid  $prod"
    if [ "$vid" = "303a" ]; then
      found_espressif=1
    fi
  fi
done
if [ "$found_espressif" = "1" ]; then
  echo "  -> Espressif device (303a) present."
  echo "     303a:1001 = ESP32-S3 built-in USB Serial/JTAG, which suggests USB is NOT locked."
else
  echo "  -> No Espressif (303a) device seen."
  echo "     Check: unit awake, pogo adapter seated, cable carries data. Then re-run."
  echo "     If still absent with a known data cable, the unit may be USB-locked."
fi

echo ""
echo "=== 2. Serial ports ==="
port=""
for p in /dev/ttyACM* /dev/ttyUSB*; do
  if [ -e "$p" ]; then
    ls -l "$p"
    if [ -z "$port" ]; then
      port="$p"
    fi
  fi
done
if [ -d /dev/serial/by-id ]; then
  ls -l /dev/serial/by-id/
fi
if [ -z "$port" ]; then
  echo "  No serial port found. Skipping step 3."
fi

echo ""
echo "=== 3. Chip and flash ID (read-only) ==="
esp=""
if command -v esptool >/dev/null 2>&1; then
  esp="esptool"
elif command -v esptool.py >/dev/null 2>&1; then
  esp="esptool.py"
fi
if [ -z "$esp" ]; then
  echo "  esptool not installed. Install with: pipx install esptool"
elif [ -n "$port" ]; then
  if [ ! -w "$port" ]; then
    echo "  No write permission on $port. Add yourself to group 'dialout' (then log out/in),"
    echo "  or run this script with sudo."
  fi
  echo "  Running: $esp --chip esp32s3 -p $port flash_id"
  "$esp" --chip esp32s3 -p "$port" flash_id
  echo "  esptool exit code: $?"
  echo "  If it printed 'Detected flash size: 16MB' the unit is open and can be backed up."
  echo "  This resets the reader. Press its power button if the screen does not come back."
fi

echo ""
echo "=== Done. Paste everything above back into the chat. ==="
