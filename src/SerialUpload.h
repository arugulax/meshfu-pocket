#pragma once

#include <Arduino.h>

// Handles "CMD:PUT <size> <crc32 hex> /Library/<path>" from the serial port:
// receives the file in acknowledged 4 KB blocks and saves it on the SD card.
// See SerialUpload.cpp for the protocol.
void handleSerialPut(const String& args);
