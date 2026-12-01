#include "pour_record.h"
#include <cstring> //memcpy, memset

namespace juggernog {
  //Shifts instead of htonl + memcpy this time.
  //building the bytes one at a time gives big endian output on any cpu
  //so nothing to convert
  namespace {
    void put_u16(uint8_t* p, uint16_t v) {
      p[0] = static_cast<uint8_t>(v >> 8);
      p[1] = static_cast<uint8_t>(v);
    }
    void put_u32(uint8_t* p, uint32_t v) {
      p[0] = static_cast<uint8_t>(v >> 24);
      p[1] = static_cast<uint8_t>(v >> 16);
      p[2] = static_cast<uint8_t>(v >> 8);
      p[3] = static_cast<uint8_t>(v);
    }
    uint16_t get_u16(const uint8_t* p) {
      return static_cast<uint16_t>((p[0] << 8) | p[1]);
    }
    uint32_t get_u32(const uint8_t* p) {
      return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
             (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
    }
  } //anonymous namespace

  std::vector<uint8_t> encode_pour_record(const PourRecord& rec) {
    std::vector<uint8_t> buf(POUR_RECORD_SIZE, 0);
    const uint8_t uid_len =
        rec.uid_len > POUR_UID_MAX ? static_cast<uint8_t>(POUR_UID_MAX) : rec.uid_len;

    put_u32(&buf[0], rec.boot_id);
    buf[4] = uid_len;
    std::memcpy(&buf[5], rec.uid, uid_len); //the rest of the 7 bytes stay zero
    put_u16(&buf[12], rec.pour_ms);
    buf[14] = static_cast<uint8_t>((rec.half ? POUR_FLAG_HALF : 0) |
                                   (rec.aborted ? POUR_FLAG_ABORTED : 0));
    put_u32(&buf[15], rec.age_ms);
    return buf;
  }

  bool decode_pour_record(const std::vector<uint8_t>& payload, PourRecord& out) {
    //check everything first, same rule as parse(). dont touch 'out' if something is wrong
    if (payload.size() != POUR_RECORD_SIZE) {
      return false;
    }
    const uint8_t uid_len = payload[4];
    if (uid_len == 0 || uid_len > POUR_UID_MAX) {
      return false;
    }

    out.boot_id = get_u32(&payload[0]);
    out.uid_len = uid_len;
    std::memset(out.uid, 0, sizeof(out.uid));
    std::memcpy(out.uid, &payload[5], uid_len);
    out.pour_ms = get_u16(&payload[12]);
    out.half = (payload[14] & POUR_FLAG_HALF) != 0;
    out.aborted = (payload[14] & POUR_FLAG_ABORTED) != 0;
    out.age_ms = get_u32(&payload[15]);
    return true;
  }
} //namespace juggernog
