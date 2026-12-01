/*
reliable.h for stop and wait ARQ over UDP 


send_reliable() sends a frame and waits until a frame with the same 
seq number comes back, or it runs out of retries 

the wait doubles after every miss (exponential backoff) and gets a little
randomness added so a bunch of senders dont all retry at the same moment 
*/

#pragma once

#include "frame.h"

#include <cstdint>
#include <cstddef>
#include <netinet/in.h> 
#include <sys/socket.h> //sockaddr_in lives here on lwIP (esp32) 
#include <sys/types.h>

namespace juggernog {

struct RetryConfig { 
  int max_retries = 5; //retransmitions after first send 
  int initial_timeout_ms = 200;
  int max_timeout_ms = 3200; //ceiling so wait doesn't get too big 
  double jitter = 0.25;   //each timeout gets moved up or down by up to this fraction 
};

struct SendStats { 
  int transmissions = 0; // 1 is where it worked first try
  int rtt_ms = -1; //-1 means no valid sample 
  bool acked = false; //did we get a ack back? 
};

//Send 'frame' to 'dest', retransmit until a frame with same seq# arrives or retry budget(5) 
//Runs out. Return true on success and fill out reply_out

bool send_reliable(int sock,  
                  const Frame& frame,
                  const sockaddr_in& dest,
                  const RetryConfig& config,
                  Frame& reply_out,
                  SendStats& stats);


// --- Backoff math so tests can check them without sockets

// doubles 'current_ms' but never goes past config.max_timeout_ms
int next_timeout_ms(int current_ms, const RetryConfig& config);

//multiplies 'timeout_ms' by a random number between 1-jitter and 1+jitter
int apply_jitter(int timeout_ms, double jitter);

// -- dropping packets on purpose, only for testing ----

// chance from 0 to 1 that a packet going out gets thrown away instead of sent, default 0 
void set_lossrate(double p);
double loss_rate();

//sendto() 
ssize_t lossy_sendto(int sock,
                    const void* buf,
                    size_t len, 
                    const sockaddr_in& dest);
} //namespace juggernog