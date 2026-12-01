#include <vector>

#include "check.h"
#include "../../pour_record.cpp" //pull in the code being tested

int main() {
  using namespace juggernog;

  PourRecord rec{};
  rec.boot_id = 0xA1B2C3D4;
  rec.uid_len = 4;
  rec.uid[0] = 0x04; rec.uid[1] = 0xAB; rec.uid[2] = 0xCD; rec.uid[3] = 0xEF;
  rec.pour_ms = 1500;  //0x05DC
  rec.half = false;
  rec.aborted = true;
  rec.age_ms = 70000;  //0x00011170

  //--- Encoding: compare against bytes i worked out by hand from the spec, big endian
  const std::vector<uint8_t> expected = {
      0xA1, 0xB2, 0xC3, 0xD4,                    //boot_id
      0x04,                                      //uid_len
      0x04, 0xAB, 0xCD, 0xEF, 0x00, 0x00, 0x00,  //uid, zero padded out to 7
      0x05, 0xDC,                                //pour_ms
      0x02,                                      //flags: aborted only
      0x00, 0x01, 0x11, 0x70,                    //age_ms
  };
  const std::vector<uint8_t> wire = encode_pour_record(rec);
  CHECK(wire.size() == POUR_RECORD_SIZE);
  CHECK(wire == expected);

  //--- Decoding the same bytes gives every field back
  PourRecord back{};
  CHECK(decode_pour_record(wire, back));
  CHECK(back.boot_id == 0xA1B2C3D4);
  CHECK(back.uid_len == 4 && back.uid[1] == 0xAB && back.uid[4] == 0x00);
  CHECK(back.pour_ms == 1500);
  CHECK(!back.half && back.aborted);
  CHECK(back.age_ms == 70000);

  //half + aborted both set -> both bits in the flags byte
  rec.half = true;
  CHECK(encode_pour_record(rec)[14] == 0x03);

  //--- Bad input
  //one byte short -> rejected and 'out' is left alone
  PourRecord untouched{};
  untouched.pour_ms = 42;
  std::vector<uint8_t> shorter(wire.begin(), wire.end() - 1);
  CHECK(!decode_pour_record(shorter, untouched));
  CHECK(untouched.pour_ms == 42);

  //uid_len of 0 or 8 cant be a real tag -> rejected
  std::vector<uint8_t> bad = wire;
  bad[4] = 0;
  CHECK(!decode_pour_record(bad, untouched));
  bad[4] = 8;
  CHECK(!decode_pour_record(bad, untouched));

  //7 byte uid fills the whole field
  rec.uid_len = 7;
  rec.uid[4] = 0x11; rec.uid[5] = 0x22; rec.uid[6] = 0x33;
  CHECK(decode_pour_record(encode_pour_record(rec), back));
  CHECK(back.uid_len == 7 && back.uid[6] == 0x33);

  CHECK_SUMMARY();
}
