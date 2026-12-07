#!/bin/bash
# Full 16 MB flash backup of an Xteink X4 Pro over USB (Linux). Read-only.
# Reads the flash twice and compares checksums, so a bad read is caught.
# Takes several minutes per read. Keep the reader charged and the pogo adapter still.
# Usage: bash x4pro_backup.sh [port]     (default port /dev/ttyACM0)

port="${1:-/dev/ttyACM0}"
stamp=$(date +%Y%m%d-%H%M%S)
outdir="$HOME/x4pro-backup-$stamp"

esp=""
if command -v esptool >/dev/null 2>&1; then
  esp="esptool"
elif command -v esptool.py >/dev/null 2>&1; then
  esp="esptool.py"
fi

if [ -z "$esp" ]; then
  echo "esptool not installed. Install with: pipx install esptool"
elif [ ! -e "$port" ]; then
  echo "Port $port not found. Run x4pro_probe.sh first."
else
  mkdir -p "$outdir"
  echo "Saving to $outdir"
  "$esp" --chip esp32s3 -p "$port" flash_id > "$outdir/flash_id.txt" 2>&1
  echo "flash_id exit code: $?"
  cat "$outdir/flash_id.txt"

  for n in 1 2; do
    echo ""
    echo "=== Read $n of 2 ==="
    "$esp" --chip esp32s3 -p "$port" -b 921600 read_flash 0 0x1000000 "$outdir/x4pro_full_read$n.bin"
    echo "read $n exit code: $?"
  done

  echo ""
  echo "=== Checksums ==="
  sum1=""
  sum2=""
  if [ -f "$outdir/x4pro_full_read1.bin" ]; then
    sum1=$(sha256sum "$outdir/x4pro_full_read1.bin" | cut -d' ' -f1)
  fi
  if [ -f "$outdir/x4pro_full_read2.bin" ]; then
    sum2=$(sha256sum "$outdir/x4pro_full_read2.bin" | cut -d' ' -f1)
  fi
  echo "read1: $sum1"
  echo "read2: $sum2"
  ls -l "$outdir"
  if [ -n "$sum1" ] && [ "$sum1" = "$sum2" ]; then
    echo "MATCH: backup is good. Copy $outdir somewhere safe (two places)."
  else
    echo "MISMATCH or missing file: do NOT trust this backup. Re-seat adapter and run again."
  fi
fi
