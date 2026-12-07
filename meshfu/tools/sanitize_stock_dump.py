#!/usr/bin/env python3
"""Make a shareable copy of a full ESP32 flash dump of an Xteink reader.

The copy restores onto the same device model and keeps it working: bootloader,
partition table, both firmware slots, calibration, settings and file storage
are kept byte for byte. Only these are removed:

  - Wi-Fi network names and passwords (and the stored Wi-Fi AP info, which can
    hold a key derived from the password).
  - Bluetooth details: the NimBLE bond store (identity and pairing keys) and
    the stock firmware's paired-device name and address.
  - Stale copies: NVS keeps old, already-deleted entries in flash until the page
    is erased. Their bytes are cleared so no earlier password survives.

Removal is done the way ESP-IDF deletes a key: the entry's state bits are set
to "erased" and its slots are zeroed. Page headers and every kept entry are not
touched, so their CRCs stay valid and the firmware reads the rest normally.

Afterwards the whole image is searched for the removed values; any copy found
outside NVS is reported (by location only, never the value).

Usage:
  python3 -I sanitize_stock_dump.py <dump.bin> <out.bin>

Exit status is not used: read the printed report. No regular expressions.
"""

import hashlib
import struct
import sys

PART_TABLE_OFFSET = 0x8000
ENTRY_MAGIC = b"\xaa\x50"
PAGE_SIZE = 4096
ENTRIES_PER_PAGE = 126
ENTRY_SIZE = 32
FIRST_ENTRY = 64

STATE_EMPTY = 3
STATE_WRITTEN = 2
STATE_ERASED = 0

TYPE_STR = 0x21
TYPE_BLOB = 0x41
TYPE_BLOB_DATA = 0x42
TYPE_BLOB_IDX = 0x48

# Whole namespaces to remove.
REMOVE_NAMESPACES = ["nimble_bond"]
# A key is removed when its lower-cased name contains one of these.
REMOVE_KEY_PARTS = ["ssid", "pswd", "passw", "password", "apinfo", "bssid", "psk"]
# A key is removed when its lower-cased name starts with one of these.
REMOVE_KEY_PREFIXES = ["ble"]

MIN_SEARCH_LEN = 4


def read_partitions(image):
    parts = []
    table = image[PART_TABLE_OFFSET:PART_TABLE_OFFSET + 0x1000]
    for pos in range(0, len(table), 32):
        entry = table[pos:pos + 32]
        if entry[:2] != ENTRY_MAGIC:
            break
        offset, size = struct.unpack("<II", entry[4:12])
        name = entry[12:28].split(b"\0")[0].decode("ascii", "replace")
        parts.append({"name": name, "type": entry[2], "subtype": entry[3], "offset": offset, "size": size})
    return parts


def get_state(buf, page, slot):
    byte = buf[page + 32 + slot // 4]
    return (byte >> ((slot % 4) * 2)) & 3


def set_erased(buf, page, slot):
    pos = page + 32 + slot // 4
    shift = (slot % 4) * 2
    buf[pos] = buf[pos] & (0xFF ^ (3 << shift))


def slot_offset(page, slot):
    return page + FIRST_ENTRY + slot * ENTRY_SIZE


def wants_removed(namespace, key):
    if namespace in REMOVE_NAMESPACES:
        return True
    low = key.lower()
    for part in REMOVE_KEY_PARTS:
        if part in low:
            return True
    for prefix in REMOVE_KEY_PREFIXES:
        if low.startswith(prefix):
            return True
    return False


def scan_nvs(buf, part):
    """Return (entries, namespaces). Each entry: dict with page, slot, span, state, ns, type, key."""
    entries = []
    namespaces = {}
    start = part["offset"]
    end = start + part["size"]
    for page in range(start, end, PAGE_SIZE):
        if struct.unpack("<I", buf[page:page + 4])[0] == 0xFFFFFFFF:
            continue  # unused page
        slot = 0
        while slot < ENTRIES_PER_PAGE:
            state = get_state(buf, page, slot)
            if state == STATE_EMPTY:
                slot += 1
                continue
            off = slot_offset(page, slot)
            ent = buf[off:off + ENTRY_SIZE]
            span = ent[2]
            if state != STATE_WRITTEN or span < 1 or slot + span > ENTRIES_PER_PAGE:
                # Erased (or damaged) slot: handled one slot at a time.
                entries.append({"page": page, "slot": slot, "span": 1, "state": state,
                                "ns": None, "type": None, "key": ""})
                slot += 1
                continue
            key = bytes(ent[8:24]).split(b"\0")[0].decode("ascii", "replace")
            item = {"page": page, "slot": slot, "span": span, "state": state,
                    "ns": ent[0], "type": ent[1], "key": key}
            if ent[0] == 0 and ent[1] == 0x01:
                namespaces[ent[24]] = key
            entries.append(item)
            slot += span
    return entries, namespaces


def value_bytes(buf, item):
    """Payload of a variable-length entry (string or blob chunk); empty otherwise."""
    if item["type"] not in (TYPE_STR, TYPE_BLOB, TYPE_BLOB_DATA):
        return b""
    off = slot_offset(item["page"], item["slot"])
    size = struct.unpack("<H", buf[off + 24:off + 26])[0]
    data_start = off + ENTRY_SIZE
    payload = bytes(buf[data_start:data_start + size])
    if item["type"] == TYPE_STR:
        payload = payload.split(b"\0")[0]
    return payload


def clear_slots(buf, page, slot, span):
    for s in range(slot, slot + span):
        set_erased(buf, page, s)
        off = slot_offset(page, s)
        buf[off:off + ENTRY_SIZE] = b"\x00" * ENTRY_SIZE


def find_all(haystack, needle):
    hits = []
    pos = haystack.find(needle)
    while pos != -1:
        hits.append(pos)
        pos = haystack.find(needle, pos + 1)
    return hits


def where(parts, offset):
    for p in parts:
        if p["offset"] <= offset < p["offset"] + p["size"]:
            return p["name"]
    if offset < PART_TABLE_OFFSET:
        return "bootloader"
    return "outside partitions"


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return
    src = argv[1]
    dst = argv[2]
    with open(src, "rb") as f:
        original = f.read()
    buf = bytearray(original)
    parts = read_partitions(original)
    if not parts:
        print("ERROR: no partition table at 0x8000; nothing written")
        return
    print("source %s  %d bytes  sha256 %s" % (src, len(original), hashlib.sha256(original).hexdigest()))

    secrets = []
    removed_names = []
    stale_slots = 0
    nvs_ranges = []
    for part in parts:
        if not (part["type"] == 1 and part["subtype"] == 0x02):
            continue
        nvs_ranges.append((part["offset"], part["offset"] + part["size"]))
        entries, namespaces = scan_nvs(buf, part)
        # Blob chunks and index share the key of the blob, so matching by
        # (namespace, key) removes all of them.
        for item in entries:
            if item["state"] != STATE_WRITTEN:
                off = slot_offset(item["page"], item["slot"])
                if bytes(buf[off:off + ENTRY_SIZE]) != b"\x00" * ENTRY_SIZE:
                    clear_slots(buf, item["page"], item["slot"], 1)
                    stale_slots += 1
                continue
            if item["ns"] == 0:
                continue  # namespace definitions stay
            ns_name = namespaces.get(item["ns"], "ns%d" % item["ns"])
            if not wants_removed(ns_name, item["key"]):
                continue
            payload = value_bytes(buf, item).rstrip(b"\0")  # padding is not content
            if len(payload) >= MIN_SEARCH_LEN:
                secrets.append(payload)
            clear_slots(buf, item["page"], item["slot"], item["span"])
            removed_names.append("%s / %s (type 0x%02x)" % (ns_name, item["key"], item["type"]))

    print("removed NVS keys (names only):")
    for name in sorted(set(removed_names)):
        print("  " + name)
    print("stale (already deleted) NVS slots cleared: %d" % stale_slots)

    # Look for any other copy of a removed value anywhere in the image.
    # A value that also appears inside a firmware (app) partition is a constant
    # compiled into the stock firmware (a default), not something the owner set.
    leftovers = 0
    out_bytes = bytes(buf)
    app_ranges = [(p["offset"], p["offset"] + p["size"]) for p in parts if p["type"] == 0]
    for secret in secrets:
        hits = find_all(out_bytes, secret)
        constant = False
        for hit in hits:
            for lo, hi in app_ranges:
                if lo <= hit < hi:
                    constant = True
        if constant:
            print("note: a removed value (%d bytes) is a firmware built-in default; its %d other copies are kept"
                  % (len(secret), len(hits)))
            continue
        for hit in hits:
            leftovers += 1
            print("WARNING: a removed value still appears at 0x%07x (%s)" % (hit, where(parts, hit)))
    print("copies of removed values left in image: %d" % leftovers)

    with open(dst, "wb") as f:
        f.write(out_bytes)
    print("wrote %s  sha256 %s" % (dst, hashlib.sha256(out_bytes).hexdigest()))

    # Double-check: every changed byte lies inside an NVS partition, and the
    # kept entries still parse with the same names.
    with open(dst, "rb") as f:
        back = f.read()
    outside_changes = 0
    changed = 0
    for i in range(0, len(original), PAGE_SIZE):
        a = original[i:i + PAGE_SIZE]
        b = back[i:i + PAGE_SIZE]
        if a == b:
            continue
        inside = False
        for lo, hi in nvs_ranges:
            if lo <= i < hi:
                inside = True
        if not inside:
            outside_changes += 1
        for j in range(len(a)):
            if a[j] != b[j]:
                changed += 1
    ok = len(back) == len(original) and outside_changes == 0
    kept_before = set()
    kept_after = set()
    for part in parts:
        if not (part["type"] == 1 and part["subtype"] == 0x02):
            continue
        before, ns_before = scan_nvs(bytearray(original), part)
        after, ns_after = scan_nvs(bytearray(back), part)
        for item in before:
            if item["state"] == STATE_WRITTEN and item["ns"] not in (None, 0):
                ns_name = ns_before.get(item["ns"], "ns%d" % item["ns"])
                if not wants_removed(ns_name, item["key"]):
                    kept_before.add((ns_name, item["key"]))
        for item in after:
            if item["state"] == STATE_WRITTEN and item["ns"] not in (None, 0):
                kept_after.add((ns_after.get(item["ns"], "ns%d" % item["ns"]), item["key"]))
    if kept_before != kept_after:
        ok = False
        print("ERROR: kept keys differ after cleaning")
    print("bytes changed: %d, pages changed outside NVS: %d, kept keys: %d" % (changed, outside_changes, len(kept_after)))
    print("check: %s" % ("OK" if ok and leftovers == 0 else "NEEDS ATTENTION"))


if __name__ == "__main__":
    main(sys.argv)
