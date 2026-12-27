#ifndef HALMET_SERIAL_H_
#define HALMET_SERIAL_H_

#include <esp_mac.h>

#include <cstdint>

// The MAC address as a number, last byte lowest. NMEA 2000 keeps only the low
// 21 bits as the unique number, so those must come from the end of the MAC,
// which differs per board. The first three bytes are the vendor prefix, shared
// by many boards.
inline uint64_t GetBoardSerialNumber() {
  uint8_t mac[6];
  esp_efuse_mac_get_default(mac);
  uint64_t serial = 0;
  for (uint8_t byte : mac) serial = (serial << 8) | byte;
  return serial;
}

#endif  // HALMET_SERIAL_H_
