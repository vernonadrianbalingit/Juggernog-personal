/*
server.cpp - UDP echo server
Binds to UDP port 9999, echoes back whatever bytes arrive

Phase 2 update: no longer echoing raw bytes. Every packet gets run
through parse() from frame.h, bad ones get logged and dropped, and a
PING gets a PONG back with the same seq number

Phase 3 update: no more double pours. every good frame gets an ACK back
(a PING gets a PONG). the pour only runs if the duplicate filter says the
frame is NEW. repeats and old frames still get an ACK, they just dont
pour again

Usage: ./server [ack-loss-rate]
  ./server 0.3  -> drops 30% of the ACKs going out, on purpose
*/

#include <arpa/inet.h>   //sockaddr_in, htons, inet_ntop
#include <sys/socket.h>  //socket, bind, recvfrom, sendto
#include <unistd.h>      //close

#include <cstdio>   //printf, perror
#include <cstdlib>  //exit
#include <cstring>  //memset
#include <string>         //std::string, std::to_string
#include <unordered_map>  //boot_ids

#include "frame.h"
#include "dedupe.h"
#include "pour_record.h"
#include "reliable.h"

namespace {
constexpr int PORT = 9999;       // UDP port number to bind to
constexpr int BUFF_SIZE = 2048;  // size of buffer for receiving data, in bytes

void handle_dispense(const juggernog::Frame& frame) {
  //Phase 5 (esp32 idf) replaces this with a REAL GPIO write to the pump relay wooooooo
  printf("  >>> POURING: %.*s\n", 
          static_cast<int>(frame.payload.size()),
          reinterpret_cast<const char*>(frame.payload.data()));
}

//Phase 5: real pour, reported by esp32 after it happened 
void handle_pour_event(const juggernog::PourRecord& rec) { 
  char uid[juggernog::POUR_UID_MAX * 2 + 1]= ""; //convert to hex, each byte is 2 hex chars, 1 more for null terminator
  for (int i = 0; i < rec.uid_len; ++i) {
    snprintf(uid + i * 2, 3, "%02X", rec.uid[i]);
  }
  printf(" >>> POUR LOGGED: cup =%s %u ms %s%s (%u ms ago, boot %08X)\n",
        uid, rec.pour_ms, rec.half ? "half" : "full", 
        rec.aborted ? ", ABORTED" : "", rec.age_ms, rec.boot_id);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1) { 
    juggernog::set_lossrate(atof(argv[1]));
    printf("Simulating %.0f%% ACK loss\n", juggernog::loss_rate() * 100.0);
  }

  // STEP 1: Ask the kernel for a UDP socket
  // settings - AF_INET = IPv4, SOCK_DGRAM = UDP, 0 = use default protocol for this socket
  // type
  //  Returns a file descriptor (small int) for the socket, or -1 on error

  int sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0) {
    perror("socket() failed");
    return 1;
  }

  // STEP 2: Bind the socket to a local address and port
  //  It tells the kernel to send UDP packets arriving at this port to our
  //  socket listen on every interface (INADDR_ANY) on port 9999.

  sockaddr_in server_addr{};                        // zero init
  server_addr.sin_family = AF_INET;                 // IPv4
  server_addr.sin_addr.s_addr = htonl(INADDR_ANY);  // listen on every interface
  server_addr.sin_port = htons(PORT);  // UDP port number to bind to, in network

  // Step 3: Bind the socket to the address
  //  after, UDP packets arriving at this port will be sent to our socket at
  //  port 9999
  if (bind(sock, reinterpret_cast<sockaddr*>(&server_addr),
           sizeof(server_addr)) < 0) {
    perror("bind() failed");
    close(sock);
    return 1;
  }

  printf("Pourtocol server listening on UDP port %d...\n", PORT);

  // has to live OUTSIDE the loop so it remembers the highest seq from each
  // peer. inside the loop it would start over on every packet
  juggernog::DuplicateFilter dedupe;

  //Last boot_id seen from each peer ("ip:port"). A device that reboots 
  // starts its SEQ at 1 again, which the filter will call stale. A new
  // boot_id tells us it's a new run so we forget the peer history 
  std::unordered_map<std::string, uint32_t> boot_ids;

  // STEP 4: Loop forever, receiving and replying to UDP packets
  uint8_t buff[BUFF_SIZE];    // buffer for receiving data
  sockaddr_in client_addr{};  // address of the client that sent the packet
  socklen_t client_len = 0;   // size of client_addr, in bytes

  for (;;) {
    client_len = sizeof(client_addr);  // must be set before recvfrom()

    // recvfrom sits here until a UDP packet shows up.
    // it fills client_addr with who sent it and gives back how many bytes
    // came in, or -1 if something went wrong
    ssize_t recv_len =
        recvfrom(sock, buff, BUFF_SIZE,
                 0,  // flags
                 reinterpret_cast<sockaddr*>(&client_addr), &client_len);

    if (recv_len < 0) {
      perror("recvfrom() failed");
      continue;  // try again to receive the next packet
    }

    // print who sends it. inet_ntop: 32-bit IPv4 address to string
    char client_ip[INET_ADDRSTRLEN];  // buffer for client IP string
    inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, sizeof(client_ip));
    const int client_port = ntohs(client_addr.sin_port);

    // STEP 5: validate it. parse() does all the checks (magic, version,
    //  length, CRC). If anything fails print why and go back to waiting,
    //   never reply to garbage because we can't trust its sequence number
    juggernog::Frame frame{};
    auto result = juggernog::parse(buff, static_cast<size_t>(recv_len), frame);
    if (result != juggernog::ParseResult::OK) {
      printf("Rejected packet from %s:%d (%zd bytes): %s\n", client_ip,
             client_port, recv_len, juggernog::parse_result_to_str(result));
      continue;
    }

    // STEP 5b: a POUR_EVENT carries a payload we have to understand before we ACK it
    // if it doesn't decode drop it
    juggernog::PourRecord pour{};
    if (frame.type == juggernog::MsgType::POUR_EVENT) { 
      if (!juggernog::decode_pour_record(frame.payload, pour)) { 
        printf("Rejected POUR_EVENT from %s:%d: bad payload (%zu bytes)\n", 
          client_ip, client_port, frame.payload.size());
        continue;
      }
      const std::string peer = std::string(client_ip) + ":" + 
        std::to_string(client_port);
      auto it = boot_ids.find(peer);
      if (it == boot_ids.end() || it->second != pour.boot_id) {
        dedupe.forget(client_addr);
        boot_ids[peer] = pour.boot_id;
      }
    }

    // STEP 6: is it new? NEW = first time this peer sent this seq.
    //  DUPLICATE/STALE = a resend of something i already handled
    const auto verdict = dedupe.check(client_addr, frame.sequence);

    printf("Frame from %s:%d  type=0x%02X  seq=%u  payload=%zu bytes [%s]\n",
           client_ip, client_port, static_cast<uint8_t>(frame.type),
           frame.sequence, frame.payload.size(),
           juggernog::verdict_to_str(verdict));

    // STEP 7: only pour for NEW frames. this is the whole point of the filter
    if (verdict == juggernog::DuplicateFilter::Verdict::NEW) {
      if (frame.type == juggernog::MsgType::DISPENSE_REQ) {
        handle_dispense(frame);
      } else if ( frame.type == juggernog::MsgType::POUR_EVENT) { 
        handle_pour_event(pour);
      }
    } else {
      printf("  (suppressed -- already handled seq=%u)\n", frame.sequence);
    }

    // STEP 8: always send the ACK, even for duplicates. if i stay quiet the
    //  sender keeps resending until it runs out of retries
    juggernog::Frame ack{};
    ack.version = juggernog::VERSION;
    ack.type = (frame.type == juggernog::MsgType::PING)
                   ? juggernog::MsgType::PONG
                   : juggernog::MsgType::ACK;
    ack.sequence = frame.sequence;
    const auto out = juggernog::serialize(ack);
    // lossy_sendto instead of sendto can drop the ACK on purpose if a
    // loss rate was set on the command line
    juggernog::lossy_sendto(sock, out.data(), out.size(), client_addr);
  }

  close(sock);  // unreachable, just in case
  return 0;
}
