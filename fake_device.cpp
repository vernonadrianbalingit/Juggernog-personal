/*
fake_device.cpp - acts like the ESP32 so i can test the server without
the hardware

sends POUR_EVENT frames through the same send_reliable() the firmware uses,
so the retry + ACK path is the real one, only the pour data is made up

usage: ./fake_device <server-ip> [count] [loss-rate]
  ./fake_device 127.0.0.1          -> one pour
  ./fake_device 127.0.0.1 5 0.4    -> five pours, drops 40% of the frames going out
*/

#include <arpa/inet.h>   //sockaddr_in, htons, inet_pton
#include <sys/socket.h>  //socket
#include <unistd.h>      //close

#include <cstdio>   //printf, fprintf, perror
#include <cstdlib>  //atoi, atof
#include <random>   //random_device for the boot_id

#include "frame.h"
#include "pour_record.h"
#include "reliable.h"

namespace {
constexpr int PORT = 9999;  // has to match the server
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    fprintf(stderr, "Usage: %s <server-ip> [count] [loss-rate]\n", argv[0]);
    return 1;
  }
  const int count = (argc > 2) ? atoi(argv[2]) : 1;
  if (argc > 3) {
    juggernog::set_lossrate(atof(argv[3]));
  }

  const int sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0) {
    perror("socket() failed");
    return 1;
  }

  // where the server is. inet_pton turns the "127.0.0.1" string into the
  // 32 bit address, gives back 1 if it worked
  sockaddr_in server_addr{};
  server_addr.sin_family = AF_INET;
  server_addr.sin_port = htons(PORT);
  if (inet_pton(AF_INET, argv[1], &server_addr.sin_addr) != 1) {
    fprintf(stderr, "Invalid server IP address: %s\n", argv[1]);
    close(sock);
    return 1;
  }

  // same as the firmware: new random boot_id every run and seq starts at 1.
  // running this twice in a row tests the server's reboot handling
  const uint32_t boot_id = std::random_device{}();
  printf("fake device, boot_id %08X\n", boot_id);

  int failures = 0;
  for (int i = 1; i <= count; ++i) {
    // made up pour: same 4 byte cup every time, pour time changes so each
    // one is easy to spot in the server log, every 2nd one is a half shot
    juggernog::PourRecord rec{};
    rec.boot_id = boot_id;
    rec.uid_len = 4;
    rec.uid[0] = 0x04; rec.uid[1] = 0xAB; rec.uid[2] = 0xCD; rec.uid[3] = 0xEF;
    rec.pour_ms = static_cast<uint16_t>(1500 + i);
    rec.half = (i % 2 == 0);
    rec.aborted = false;
    rec.age_ms = 250;

    // wrap the 19 byte record in a normal frame, seq = i
    juggernog::Frame frame{};
    frame.version = juggernog::VERSION;
    frame.type = juggernog::MsgType::POUR_EVENT;
    frame.sequence = static_cast<uint32_t>(i);
    frame.payload = juggernog::encode_pour_record(rec);

    // send and block until the matching ACK comes back or we run out of retries
    juggernog::Frame reply{};
    juggernog::SendStats stats{};
    const juggernog::RetryConfig config{};
    if (juggernog::send_reliable(sock, frame, server_addr, config, reply, stats)) {
      printf("seq %d acked after %d transmission(s)\n", i, stats.transmissions);
    } else {
      printf("seq %d NOT acked after %d transmission(s)\n", i, stats.transmissions);
      failures++;
    }
  }

  close(sock);
  return failures ? 1 : 0;  // non zero exit if any pour never got ACKed
}
