# MeshFu Pocket web flasher

A static web page that installs or updates MeshFu Pocket on an Xteink X4 Pro or X3 from Chrome or
Edge over a USB cable (Web Serial). Web Serial works only on pages served over **https** (or from
`localhost`).

## What it does

1. **Identifies the reader before anything is written.** Over the cable it reads the chip type, the
   flash size, the partition table and the program headers, and compares them with
   `devices.json`:
   - the chip must match (X4 Pro: ESP32-S3, X3: ESP32-C3) and the flash must be 16 MB, so X3
     firmware can never go on an X4 Pro or the reverse;
   - a reader running a CrossPoint or MeshFu Pocket build is identified by the model its version
     names (`-x4pro` …); a build for another model (for example `-x4c`, the X4 Classic, which has
     the same chip as the X4 Pro) is refused;
   - a reader with stock firmware is identified by its stock partition table;
   - anything else (blank, damaged, unknown firmware) stops, and the person must type the model
     printed on the reader to go on.
   The checks run again on the connection that writes, in case the cable was moved.
2. **Backs up** the whole 16 MB flash to a file, every piece checked against the reader.
3. **Install** erases the flash and writes the full image. **Update** writes only the program and
   keeps settings; it is offered only when the reader already has this build's partition layout.
4. Every download is checked against the sha256 in `builds.json`, and every write is verified by the
   reader (MD5).

## Publish a build

    pio run -e x4pro
    python3 flasher/tools/add_build.py x4pro .pio/build/x4pro <version>

Then serve the `flasher/` folder over https (any static web server). The firmware files under
`flasher/firmware/` are not kept in git; they are attached to each release.

## Third-party code

- `vendor/esptool.js`: esptool-js by Espressif Systems, Apache License 2.0 (`vendor/esptool.LICENSE`).
  The bundle includes pako (MIT and Zlib licenses).
- `md5.js` is written for this page (RFC 1321).
