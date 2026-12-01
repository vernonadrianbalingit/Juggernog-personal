# proto = the Pourtocol wire code (framing, CRC, retries, pour records).
# I'm not making a firmware copy of these files. The ESP32 builds the exact
# same .cpp files the Mac server builds, pulled from the repo root, so if I
# fix a bug in frame.cpp both sides get the fix. Only one version to maintain.

# This file lives in firmware/components/proto/, so going up three folders
# lands on the repo root where frame.cpp and the rest sit.
set(PROTO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")

idf_component_register(SRCS "${PROTO_ROOT}/frame.cpp"        # build/parse frames
                            "${PROTO_ROOT}/crc32.cpp"        # checksum on every frame
                            "${PROTO_ROOT}/reliable.cpp"     # ACKs + resend logic
                            "${PROTO_ROOT}/pour_record.cpp"  # pour data packed into a frame
                       # Lets firmware code #include "frame.h" etc. straight
                       # from the repo root, same as the Mac side does.
                       INCLUDE_DIRS "${PROTO_ROOT}"
                       # Needs lwip: frame.cpp uses htonl/ntohl from
                       # <arpa/inet.h>, and reliable.cpp uses sockets + poll().
                       # On the Mac the OS gives us those; on the ESP32 lwip does.
                       REQUIRES lwip)
