# MeshFu Pocket for the Xteink X4 Pro

MeshFu Pocket is open firmware for small e-ink readers, based on CrossPoint Reader: a full
e-reader plus a Meshtastic client. The reader pairs over Bluetooth with a separate Meshtastic node
and syncs on demand. This branch (`main`) is the **Xteink X4 Pro** build; the X3 build is on the
`x3` branch.

| Path | What it is |
|---|---|
| repository root | Firmware: CrossPoint Reader with MeshFu Pocket. Build target `x4pro`. |
| `meshfu/docs/MESHFU_POCKET.md` | Features, status and plans. |
| `meshfu/branding/` | MeshFu Pocket logo and wordmark. |
| `meshfu/tests/mesh_codec/` | Host checks of the Meshtastic codec against Google's protobuf library. |
| `meshfu/tools/` | Backup, probe, log and word-list tools. |

## Install a release image

Release images are attached to the repository's releases. Back up your reader first
(`meshfu/tools/x4pro_backup.sh`): this replaces the stock firmware.

Coming from stock firmware (or another layout), write the full image:

    esptool --chip esp32s3 -p <port> write-flash 0x0 meshfu-pocket-x4pro-<version>.factory.bin

Updating a reader that already runs CrossPoint or MeshFu Pocket:

    esptool --chip esp32s3 -p <port> write-flash 0x10000 meshfu-pocket-x4pro-<version>.bin

## Build

    pio run -e x4pro

Development builds can add `-DMESHFU_SERIAL_UPLOAD` to accept file uploads over the cable
(`meshfu/tools/push_files.py`); release images leave it out.

## Credits and licenses

MeshFu Pocket is a fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader)
(MIT License, see `LICENSE`); the MeshFu Pocket additions are under the same MIT License.
The built-in word list for suggestions comes from [wordfreq](https://github.com/rspeer/wordfreq)
3.1.1 by Robyn Speer et al.; its data is licensed CC BY-SA 4.0.

Meshtastic® is a registered trademark of Meshtastic LLC. Xteink is the maker of the readers named
here. MeshFu Pocket is not affiliated with Meshtastic LLC, Xteink, or the CrossPoint Reader project.
