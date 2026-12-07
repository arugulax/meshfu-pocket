// Serial file upload for development: copy books onto the SD card over the
// USB cable when nobody is at the reader (File Transfer and USB drive need
// button presses). Used by meshfu/tools/push_files.py.
//
//   host:   CMD:PUT <size> <crc32 hex> /Library/<path>\n
//   reader: PUT_READY            (or PUT_FAIL <reason>)
//   host:   blocks of up to 4096 bytes; after each block the reader answers
//           K (ok, send the next) or PUT_FAIL <reason>
//   reader: PUT_OK <crc32 hex>   once all bytes are written and the CRC matches
//
// Writes only below /Library/, to <path>.part first, renamed when complete.
// The serial receive buffer grows to 4 KB only during a transfer (default
// 256 bytes overflows and drops data); 4 KB internal RAM while running, none
// otherwise.

#include "SerialUpload.h"

#include <Arduino.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>
#include <esp_rom_crc.h>

#include <memory>

namespace {

constexpr size_t kBlock = 4096;
constexpr uint32_t kMaxSize = 256u * 1024u * 1024u;
constexpr uint32_t kTimeoutMs = 5000;
const char kRoot[] = "/Library/";

bool safePath(const String& path) {
  if (!path.startsWith(kRoot)) return false;
  if (path.indexOf("..") >= 0) return false;
  if (path.indexOf('\\') >= 0) return false;
  if (path.length() <= sizeof(kRoot) || path.length() > 240) return false;
  return !path.endsWith("/");
}

void fail(const char* reason) {
  logSerial.printf("PUT_FAIL %s\n", reason);
  LOG_ERR("PUT", "%s", reason);
}

}  // namespace

void handleSerialPut(const String& args) {
  // args: "<size> <crc> <path>"
  const int s1 = args.indexOf(' ');
  const int s2 = s1 < 0 ? -1 : args.indexOf(' ', s1 + 1);
  if (s1 < 0 || s2 < 0) {
    fail("usage");
    return;
  }
  const uint32_t size = static_cast<uint32_t>(strtoul(args.substring(0, s1).c_str(), nullptr, 10));
  const uint32_t want = static_cast<uint32_t>(strtoul(args.substring(s1 + 1, s2).c_str(), nullptr, 16));
  String path = args.substring(s2 + 1);
  path.trim();
  if (!safePath(path)) {
    fail("path must be under /Library/");
    return;
  }
  if (size == 0 || size > kMaxSize) {
    fail("size");
    return;
  }
  const int slash = path.lastIndexOf('/');
  if (slash > 0) Storage.mkdir(path.substring(0, slash).c_str());
  const String part = path + ".part";
  HalFile file;
  if (!Storage.openFileForWrite("PUT", part, file)) {
    fail("open");
    return;
  }
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[kBlock]);
  if (!buf) {
    file.close();
    Storage.remove(part.c_str());
    fail("memory");
    return;
  }
  // Full CPU clock for the transfer (idle clock on the X3 is 10 MHz).
  powerManager.setPowerSaving(false);
  logSerial.setRxBufferSize(kBlock + 256);
  logSerial.setTimeout(kTimeoutMs);
  LOG_INF("PUT", "receiving %lu bytes to %s", static_cast<unsigned long>(size), path.c_str());
  logSerial.print("PUT_READY\n");

  uint32_t got = 0;
  uint32_t crc = 0;
  bool ok = true;
  while (got < size) {
    const size_t want_now = (size - got) < kBlock ? (size - got) : kBlock;
    // Bulk reads from the receive queue (readBytes() goes byte by byte).
    size_t n = 0;
    uint32_t lastData = millis();
    while (n < want_now) {
      const int avail = logSerial.available();
      if (avail > 0) {
        const size_t take = static_cast<size_t>(avail) < (want_now - n) ? static_cast<size_t>(avail) : (want_now - n);
        n += logSerial.read(buf.get() + n, take);
        lastData = millis();
      } else if (millis() - lastData > kTimeoutMs) {
        break;
      } else {
        delay(1);
      }
    }
    if (n != want_now) {
      fail("timeout");
      ok = false;
      break;
    }
    if (file.write(buf.get(), n) != n) {
      fail("write");
      ok = false;
      break;
    }
    crc = esp_rom_crc32_le(crc, buf.get(), n);
    got += n;
    logSerial.print("K\n");
  }
  file.close();
  logSerial.setRxBufferSize(256);
  logSerial.setTimeout(1000);
  if (ok && crc != want) {
    fail("crc");
    ok = false;
  }
  if (!ok) {
    Storage.remove(part.c_str());
    return;
  }
  if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
  if (!Storage.rename(part.c_str(), path.c_str())) {
    fail("rename");
    return;
  }
  logSerial.printf("PUT_OK %08lx\n", static_cast<unsigned long>(crc));
  LOG_INF("PUT", "saved %s", path.c_str());
}
