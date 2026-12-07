# MeshFu Pocket for the Xteink X3

MeshFu Pocket is open firmware for small e-ink readers, based on CrossPoint Reader: a full
e-reader plus a Meshtastic client. The reader pairs over Bluetooth with a separate Meshtastic node
and syncs on demand. This branch (`x3`) is the **Xteink X3** build; the X4 Pro build is on `main`.

On the X3, MeshFu Pocket has **limited capabilities due to hardware constraints**: no PSRAM, so
message limits are smaller than on the X4 Pro (see `meshfu/docs/X3.md`). Button-only readers get a
quick keyboard (two presses per letter), word suggestions and quick replies.

| Path | What it is |
|---|---|
| repository root | Firmware: CrossPoint Reader with MeshFu Pocket. Build target `default`. |
| `meshfu/docs/X3.md` | X3 hardware facts, build fix, install steps and measurements. |
| `meshfu/docs/MESHFU_POCKET.md` | Features, status and plans. |
| `meshfu/branding/` | MeshFu Pocket logo and wordmark. |
| `meshfu/tests/mesh_codec/` | Host checks of the Meshtastic codec against Google's protobuf library. |
| `meshfu/tools/` | Backup, probe, log and word-list tools. |

## Install a release image

Release images are attached to the repository's releases. Back up your reader first: this
replaces the stock firmware. The X3's stock partition layout differs, so the first install must
write the full image:

    esptool --chip esp32c3 -p <port> write-flash 0x0 meshfu-pocket-x3-<version>.factory.bin

Later updates can write the app alone:

    esptool --chip esp32c3 -p <port> write-flash 0x10000 meshfu-pocket-x3-<version>.bin

## Build

    pio run -e default

The ESP32-C3 build needs a fix with PlatformIO Core 6.2.0 (see `meshfu/docs/X3.md`).
Development builds can add `-DMESHFU_SERIAL_UPLOAD` to accept file uploads over the cable
(`meshfu/tools/push_files.py`); release images leave it out.

## Credits and licenses

MeshFu Pocket is a fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader)
(MIT License, see `LICENSE`); the MeshFu Pocket additions are under the same MIT License.
The built-in word list for suggestions comes from [wordfreq](https://github.com/rspeer/wordfreq)
3.1.1 by Robyn Speer et al.; its data is licensed CC BY-SA 4.0.

Meshtastic® is a registered trademark of Meshtastic LLC. Xteink is the maker of the readers named
here. MeshFu Pocket is not affiliated with Meshtastic LLC, Xteink, or the CrossPoint Reader project.
