/* 
pour_record.h - the payload of a POUR_EVENT frame 

From phase 5: ESP sends one of these after every pour. Shared by the firmware
(encode) and the server (decode). Both sides will agree by construction 
Big endian for all multi byte fields, same as the frame header 

offset 0: BOOT_ID (4 bytes) random number device picks at boot (prevents stale seq #)
offset 4: UID_LEN (1 byte) 4 or 7 
offset 5: UID (7 bytes) NFC tag uid, zero padded
offset 12: POUR_MS (2 bytes), how long the pump ran for 
offset 14: FLAGS (1 byte) , bit 0 for half shot, bit 1 for aborted 
offset 15: AGE_MS (4 bytes) how long ago the pour ended, measured when the frame is sent
*/

#pragma once 
#include <cstddef>
#include <cstdint>
#include <vector> 

namespace juggernog { 
  constexpr size_t POUR_RECORD_SIZE = 19;
  constexpr size_t POUR_UID_MAX = 7;
  constexpr uint8_t POUR_FLAG_HALF = 0x01;
  constexpr uint8_t POUR_FLAG_ABORTED = 0x02;

  struct PourRecord { 
    uint32_t boot_id;
    uint8_t uid_len;
    uint8_t uid[POUR_UID_MAX];
    uint16_t pour_ms;
    bool half;
    bool aborted;
    uint32_t age_ms;
  };

  //PourRecord -> the 19 payload bytes 
  std::vector<uint8_t> encode_pour_record(const PourRecord& rec);

  //palod bytes -> PourRecrd. returns false and leaves 'out' along if the size is wrong 
  // or UID_LEN is impossible 
  bool decode_pour_record(const std::vector<uint8_t>& payload, PourRecord& out);
} //namespace juggernog