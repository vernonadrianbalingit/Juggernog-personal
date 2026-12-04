# Juggernog

[![CI](https://github.com/vernonadrianbalingit/Juggernog-personal/actions/workflows/ci.yml/badge.svg)](https://github.com/vernonadrianbalingit/Juggernog-personal/actions/workflows/ci.yml)

Juggernog is a networked drink dispenser I'm building on an ESP32. Tap an NFC
tag, put a cup under the spout, and it pours. Every pour is then reported over
Wi-Fi to a server on my laptop.

Here's a [45 second demo video](https://youtu.be/K2DlIMISz1o) of a pour, the
circuit and the case.

The device and server talk using Pourtocol, a small binary protocol I wrote on
top of UDP in C++20. There are no networking libraries, just sockets. I built
the protocol on my laptop first (phases 1-3), and the ESP32 firmware compiles
those exact same `.cpp` files, so there is only one copy of the wire code.

![system diagram](docs/system-diagram.png)

## Progress

- [x] Phase 1: UDP echo server/client
- [x] Phase 2: binary frame format with CRC-32
- [x] Phase 3: reliability (ACKs, retransmit with exponential backoff, duplicate detection)
- [x] Phase 5: ESP32 firmware on FreeRTOS (ESP-IDF)
  - [x] M1: first pour (relay, pump task, button trigger)
  - [x] M2: cup detection with the HC-SR04
  - [x] M3: cup identity with a PN532 NFC reader
  - [x] M4: session state machine
  - [x] M5: Wi-Fi and pour events over Pourtocol, with store and forward
  - [x] M6: feedback (LEDs and buzzer)
  - [ ] OTA updates
- [x] Circuit mounted in the case, cup thresholds and pour times calibrated
- [ ] Website: accounts, a leaderboard, and a cutoff (see [What's next](#whats-next))

## Why UDP and not TCP?

The messages are tiny and the slow part is the pump, not the network. I want
short timeouts I can tune and memory use I can predict on a microcontroller,
and TCP doesn't really give me either. So I'm using UDP and adding only the
reliability I actually need. That's also the main thing I wanted to learn from
this project.

## Frame format

Everything multi-byte is big-endian.

```
 0       2     3      4              8        10           10+LEN
 +-------+-----+------+--------------+--------+--- ... ---+--------+
 | MAGIC | VER | TYPE |   SEQUENCE   |  LEN   |  PAYLOAD  | CRC-32 |
 |  (2)  | (1) | (1)  |     (4)      |  (2)   |  (LEN)    |  (4)   |
 +-------+-----+------+--------------+--------+--- ... ---+--------+
```

- **MAGIC**: always `0x50 0x43` ("PC"). Anything else sent to the port gets dropped right away.
- **VER**: protocol version, currently 1.
- **TYPE**: PING `0x01`, PONG `0x02`, ACK `0x03`, DISPENSE_REQ `0x10`, DISPENSE_ACK `0x11`, STATUS_REQ `0x20`, STATUS_RES `0x21`, POUR_EVENT `0x30`.
- **SEQUENCE**: matches replies to requests, and the server uses it to spot retransmits.
- **LEN**: payload length, max 1024.
- **CRC-32**: same polynomial Ethernet uses, computed over everything before it.

The header plus CRC is 14 bytes, so an empty PING is 14 bytes on the wire.
Here's one in Wireshark: `5043` magic, version `01`, type `01`, seq `00000001`,
len `0000`, then the CRC.

![PING frame in Wireshark](docs/phase2-wireshark-ping.png)

The parser checks things in this order and returns a different error code for
each: `TOO_SHORT`, `BAD_MAGIC`, `BAD_VERSION`, `LENGTH_MISMATCH`, `BAD_CRC`. It
has to check the header first, because it doesn't know where the CRC is until
it's read the length field. Fields are read with `memcpy` instead of casting
pointers, since unaligned reads can crash on some ARM chips.

## Reliability

UDP drops packets silently, so phase 3 adds the smallest thing that makes a
pour request actually arrive: stop-and-wait. The client sends one request and
doesn't move on until it gets an ACK with the same sequence number back.

```
 client                                server
   |--- DISPENSE_REQ seq=1 ------------->|  pour, remember seq=1
   |<------------------------ ACK seq=1 -|
   |
   |--- DISPENSE_REQ seq=2 ------X       |  lost
   |   (200ms timeout)                   |
   |--- DISPENSE_REQ seq=2 ------------->|  pour, remember seq=2
   |<------------------------ ACK seq=2 -|
   |
   |--- DISPENSE_REQ seq=3 ------------->|  pour, remember seq=3
   |       X <--------------- ACK seq=3 -|  lost
   |   (200ms timeout)                   |
   |--- DISPENSE_REQ seq=3 ------------->|  seq=3 again: DUPLICATE, don't pour
   |<------------------------ ACK seq=3 -|  still ACK it so the client stops
```

On the client side, `send_reliable()` sends the frame and then `poll()`s the
socket until a reply with the matching seq shows up or the timeout runs out.
On a timeout it sends again and doubles the wait: 200ms, 400ms, 800ms, 1600ms,
3200ms (capped there). Each timeout also gets +/-25% random jitter so a bunch
of clients that lost packets at the same moment don't all retry at the same
moment. After 5 retransmits it gives up and returns `false`.

RTT is only recorded when the first copy got the ACK. If the frame was
retransmitted there's no way to know which copy the ACK is answering, so that
sample gets thrown out (this is the Karn/Partridge rule from TCP).

On the server side there's a `DuplicateFilter` that keeps the last seq it saw
from each `(IP, port)`. Every valid frame comes back as `NEW`, `DUPLICATE`
(same seq as last time) or `STALE` (older seq). The server only pours on
`NEW`, but it ACKs everything, because the reason the client is retransmitting
might be that the last ACK got lost. So a request can show up on the wire more
than once but the pump only runs once, which is the part I actually care about.

To test any of this I needed packet loss, and loopback doesn't have any.
`lossy_sendto()` wraps `sendto()` and skips the call with some probability
(and still returns success, since that's what real UDP loss looks like from
the sender's side). The server uses it for ACKs and the client for requests, so
both directions can be tested from the command line.

### What it looks like

Client at 50% request loss. seq=3 needed 5 tries, but all 5 requests got
through:

![client at 50% loss](docs/phase3-client-50-loss.png)

The server for the same run. Each seq is `NEW` once and pours once, even the
one that was sent 5 times:

![server at 50% loss](docs/phase3-server-50-loss.png)

Wireshark on loopback during a 50% loss run. The dropped copies never reach the
wire (the drop happens before `sendto`), so what you see is the gap: frame 9
is the ACK for seq=1 at 25.688s, then nothing for ~170ms until the retransmit
of seq=2 goes out at 25.859s. That's the first timeout (200ms minus jitter).

![retransmit in Wireshark](docs/phase3-wireshark-retransmit.png)

At 90% loss some requests burn through all 6 transmissions and give up:

![client at 90% loss](docs/phase3-client-90-loss.png)

At 100% loss nothing gets through, and `time` shows the backoff schedule
adding up: 200 + 400 + 800 + 1600 + 3200 + 3200 = 9400ms, give or take
jitter.

![client at 100% loss with timing](docs/phase3-client-100-loss-timing.png)

## The device

The firmware runs on an ESP32 (WROOM-32) with ESP-IDF and FreeRTOS. The
hardware is an HC-SR04 ultrasonic sensor to see the cup, a PN532 NFC reader
(I2C) to know whose cup it is, a relay that switches the pump, and two LEDs
and a buzzer so you can tell what it's doing. The pump runs on its own
battery, so the relay contact is the only thing connecting it to the ESP32
side.

Here's the circuit on the bench, before it went into the case:

![the circuit outside the case](docs/circuit.jpg)

A pour goes through a small state machine:

```
 IDLE --tag scanned--> SCANNED --cup placed--> CUP_CONFIRMED --500ms settle--> DISPENSING
   ^                      |                                                        |
   |                 10s, no cup                                               pour done
   |                      v                                                        v
   +------------------- IDLE <-------------cup removed------------------- AWAIT_REMOVAL
```

The scan always comes first. If nobody places a cup within 10 seconds the
session is cancelled, and if the cup is lifted mid-pour the pump stops right
away and the pour is recorded as aborted.

Each job is its own FreeRTOS task, and they only talk through an event queue:

| Task | Core | Priority | Job |
|---|---|---|---|
| `pump` | 1 | 10 | runs the relay for the requested time, with a hard 5 s ceiling |
| `ctrl` | 1 | 8 | feeds events into the session state machine and acts on the result |
| `sensor` | 1 | 5 | pings the HC-SR04 every 60 ms and filters the readings |
| `nfc` | 1 | 4 | polls the PN532 for tags |
| `uplink` | 0 | 3 | delivers pour records to the server (shares core 0 with Wi-Fi) |
| `ui` | 1 | 2 | drives the LEDs and plays the buzzer jingles, lowest priority so it can't delay the pump |

The LEDs and buzzer are the feedback. The yellow LED is solid once a tag is
scanned and blinks while the pump runs. The red LED comes on when a session
is cancelled or a pour is aborted. Each of those also gets a short jingle,
going up for a good pour and going down for a bad one. The buzzer is a
passive piezo, so the pitch is just the frequency of a PWM square wave.

The controller never waits on any of this. It drops a cue into the `ui`
task's queue and moves on, and if that queue is full the cue is dropped. The
`ui` task also has the lowest priority, so a jingle can't hold up the pump.

The pour path doesn't depend on the network. Wi-Fi and the uplink start last,
sit on the other core, and only ever receive finished records, so a dead
router can't stop or delay a pour.

Ultrasonic readings are noisy, so the cup filter takes the median of the last
5 readings and needs 3 in a row past a threshold before it changes its mind.
There are two thresholds (near = cup present, far = cup gone) with a gap
between them, so a cup sitting right at the edge doesn't flicker. No echo at
all counts as "no cup", so the pump can't run blind.

The circuit now lives inside the case, and everything was tuned there. With
the sensor mounted where it will stay, closer than 5 cm means a cup is there
and farther than 9 cm means it's gone. The pour times were measured against a
real shot: the pump runs 1.5 s for a full shot and 1 s for a half.

The state machine, the cup filter and the PN532 frame parser are plain C with
no FreeRTOS or hardware calls in them, so they are unit tested on my laptop.

## Pour events

After every pour the device sends one `POUR_EVENT` frame with a 19-byte
payload:

```
 0          4         5             12        14      15         19
 +----------+---------+-------------+---------+-------+----------+
 | BOOT_ID  | UID_LEN |     UID     | POUR_MS | FLAGS |  AGE_MS  |
 |   (4)    |   (1)   |     (7)     |   (2)   |  (1)  |   (4)    |
 +----------+---------+-------------+---------+-------+----------+
```

- **BOOT_ID**: a random number the device picks at boot. The sequence number
  restarts at 1 on every boot, so the server uses this to tell "seq 1 again"
  (a duplicate) from "seq 1 of a new run", and forgets the old history when it
  changes.
- **UID_LEN / UID**: the NFC tag that was scanned (4 or 7 bytes, zero padded).
- **POUR_MS**: how long the pump actually ran.
- **FLAGS**: bit 0 = half shot, bit 1 = aborted.
- **AGE_MS**: how long ago the pour ended, measured when the frame is sent.
  The ESP32 has no wall clock, so it sends the age and the server works out
  the time.

Here is a real one from the ESP32 (192.168.2.5) to the server, 33 bytes: the
14 bytes of framing plus the 19-byte record. Type `30`, seq `00000006`, len
`0013`, then boot id `4aa0babf`, uid length `07`, the 7-byte UID, `01f3` =
499 ms, flags `00`, age `00000000`, and the CRC.

![POUR_EVENT frame in Wireshark](docs/milestone5_NetworkingPOUR_EVENT.png)

And the server's ACK 1.5 ms later. It's 14 bytes, type `03`, no payload, and
it carries the same seq `00000006` so the device knows which record got
through:

![ACK frame in Wireshark](docs/milestone5_NetworkingACKFrame.png)

### Loss on real hardware

The uplink uses the same `send_reliable()` from phase 3, unchanged. This is
the server dropping 50% of its ACKs (`./server 0.5`) while I pour. On the
ESP32, seq 10 needed 4 transmissions before it saw an ACK:

![ESP32 log at 50% ACK loss](docs/milestone5_server_50Loss_ESP.png)

The server for the same run. seq 10 arrives 4 times, is `NEW` once and
`DUPLICATE` three times, so the pour is logged exactly once:

![server at 50% ACK loss](docs/milestone5_server50Loss_server.png)

### Store and forward

If `send_reliable()` runs out of retries (server down, Wi-Fi gone) the record
is not thrown away. The uplink task keeps it, waits, and tries again, doubling
the wait from 1 s up to 30 s. Pours that finish in the meantime wait in a
queue of 32.

Here I killed the server and poured. seq 7 fails twice, then gets through once
the server is back:

![ESP32 retrying while the server is down](docs/milestone5_serveroff_to_pour.png)

The server after the restart. The pour shows up as `NEW` with
`20586 ms ago`, which is the `AGE_MS` field: the pour really did happen about
20 seconds before it was delivered.

![server receiving the delayed pour](docs/milestone5_serveroff_to_pourSERVERUP.png)

## What's next

Right now the server only knows that a tag UID poured. The next step is to
make that mean something to the people using it.

1. **Cutoff (the most important one).** If someone has "hydrated too much",
   the machine refuses to pour for their tag. There are two limits per
   person: a maximum number of shots in total, and a maximum per hour. This is
   the first time the server gets a say in a pour. Until now the device
   decides everything on its own and only reports afterwards, so this needs a
   new request/reply in Pourtocol.
   - If the device can't reach the server, it pours anyway and reports the
     pour once it reconnects. A bad connection never stops the machine.
   - A tag that isn't linked to an account still pours.
2. **Accounts.** A website where people sign up on their phone. To link a cup
   they hit sync and then have 15 seconds to scan its tag on the machine.
   After that a pour belongs to a person instead of a UID.
3. **Leaderboard.** Built from the pour records the server already receives.
4. **OTA updates.** Flash new firmware over Wi-Fi, now that the board is
   closed up inside the case. A pour and an update must never run at the same
   time.

## Files

| File | |
|---|---|
| `frame.h/.cpp` | Frame struct, `serialize()`, `parse()` |
| `crc32.h/.cpp` | table-based CRC-32 |
| `reliable.h/.cpp` | `send_reliable()` (stop-and-wait, backoff, jitter) and `lossy_sendto()` |
| `dedupe.h/.cpp` | `DuplicateFilter`, last seq per peer -> NEW / DUPLICATE / STALE |
| `pour_record.h/.cpp` | encode/decode for the POUR_EVENT payload, shared by firmware and server |
| `server.cpp` | validates frames, logs new POUR_EVENTs, pours on new DISPENSE_REQs, ACKs anything valid, PONGs PINGs |
| `client.cpp` | sends N DISPENSE_REQs with `send_reliable()` and prints transmissions + RTT |
| `fake_device.cpp` | pretends to be the ESP32 and sends POUR_EVENTs, for testing the server without hardware |
| `test_frame.cpp` | unit tests |
| `firmware/main/` | `app_main`, starts everything in order (relay off first) |
| `firmware/components/relay`, `pump` | relay driver and the pump task |
| `firmware/components/hcsr04` | HC-SR04 driver, cup filter, sensor task |
| `firmware/components/pn532` | PN532 driver, frame parser, NFC task |
| `firmware/components/session` | session state machine and the controller task |
| `firmware/components/net` | Wi-Fi and the uplink task |
| `firmware/components/ui` | LEDs and buzzer task |
| `firmware/components/proto` | builds the repo-root protocol files for the ESP32 |
| `firmware/host_tests/` | firmware logic tests that run on a laptop |

## Building

Needs clang++ (C++20) on macOS or Linux.

```bash
make
make test
```

Run the server in one terminal and the client in another. Both take an
optional loss rate (0.0 to 1.0); the server drops that fraction of ACKs and
the client drops that fraction of requests.

```bash
./server              # or ./server 0.3 to drop 30% of ACKs
./client 127.0.0.1    # one dispense request
./client 127.0.0.1 0.3 5   # 5 requests, 30% of them dropped on purpose
```

```
Simulating 30% request loss
--- seq=1 ---
  ACKed after 1 transmission(s), rtt=0ms
--- seq=2 ---
  ACKed after 1 transmission(s), rtt=0ms
--- seq=3 ---
  ACKed after 3 transmission(s), rtt=n/a (Karn/Partridge its retransmitted cannot rtt)
--- seq=4 ---
  ACKed after 1 transmission(s), rtt=0ms
--- seq=5 ---
  ACKed after 1 transmission(s), rtt=0ms

5/5 request(s) delivered.
```

(rtt=0ms is just loopback being faster than a millisecond.)

On the server side, a retransmit caused by a lost ACK shows up like this:

```
Frame from 127.0.0.1:53651  type=0x10  seq=3  payload=21 bytes [NEW]
  >>> POURING: amount=30,user=adrian
Frame from 127.0.0.1:53651  type=0x10  seq=3  payload=21 bytes [DUPLICATE]
  (suppressed -- already handled seq=3)
```

If you send it something that isn't a Pourtocol frame, the server rejects it
and prints why:

```bash
echo "random garbage" | nc -u 127.0.0.1 9999
# Rejected packet from 127.0.0.1:54321 (15 bytes): BAD_MAGIC
```

### Firmware

Needs ESP-IDF (I'm on v6.1) and an ESP32.

```bash
cd firmware
idf.py menuconfig      # "Pourtocol" menu: Wi-Fi SSID, password, server IP and port
idf.py -p /dev/cu.usbserial-XXXX flash monitor
```

The Wi-Fi settings land in `sdkconfig`, which is gitignored. Run `./server` on
the machine whose IP you entered, and each pour prints a `POUR LOGGED` line.

No hardware? `fake_device` sends the same frames through the same code:

```bash
./fake_device 127.0.0.1          # one pour
./fake_device 127.0.0.1 5 0.4    # five pours, 40% of the frames dropped
```

## Tests

`make test` runs 49 checks: frame round trips (with and without a payload),
each way a frame can be rejected, the standard CRC-32 check value
(`"123456789"` -> `0xCBF43926`), the backoff schedule and jitter bounds, the
duplicate filter (including two peers with the same seq), and two end-to-end
tests that spin up a fake server on a second thread: one that ignores the
first two requests and checks the client retransmits until ACKed, and one
that never answers and checks the client gives up after the right number of
tries. CI runs them on every push.

![make test and server output](docs/phase2-server-and-tests.png)

The firmware logic has its own tests that run on a laptop, no ESP32 needed:
the cup filter, the PN532 frame parser, every transition of the session state
machine, and the pour record encoding.

```bash
make -C firmware/host_tests test
```

## Known issues / TODO

- Stop-and-wait means one request in flight at a time. Fine for a pump, but
  it would be slow for anything chattier.
- The duplicate filter only remembers the last seq per peer, so it won't
  catch a very old packet that arrives after a newer one from the same client
  (it'll be marked STALE and ignored, which is the right thing anyway). It
  also never forgets peers, so the map grows with every new client port.
- The client restarts at seq=1 every run. It gets away with it because the
  kernel hands it a new source port each time, so the server sees it as a new
  peer. The ESP32 solves this properly with the random `BOOT_ID` in each pour
  record.
- Unsent pour records live in RAM. If the device loses power while the server
  is unreachable, those records are gone, and only 32 can wait at once.
- The 499 ms pours in the screenshots are from before the pour times were
  calibrated. A real full shot is 1.5 s.
- The cup thresholds only hold for where the sensor sits in the case now. If
  the mount moves they have to be measured again.
- The server prints pour records and keeps nothing. There is no database yet,
  and a tag UID isn't tied to a person.
- Anyone holding a tag can pour as often as they want. Nothing can refuse a
  pour yet.
- CI only builds and tests the laptop side. The firmware host tests and the
  ESP-IDF build are run by hand.
- The CRC only catches corruption. It doesn't stop someone from forging a frame
  (there's no authentication).
- IPv4 only, and the server is single-threaded.
