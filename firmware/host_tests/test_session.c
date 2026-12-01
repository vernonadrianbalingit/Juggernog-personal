#include "check.h"
#include "../components/session/session.c" //pull in the code being tested
#include "session.h"

static event_t ev(evt_type_t type) {
  event_t e = { .type = type };
  return e;
}

static event_t tag(uint8_t first_byte) {
  event_t e = { .type = EVT_TAG, .uid = { first_byte, 0x22, 0x33, 0x44 }, .uid_len = 4 };
  return e;
}

static action_t step(session_t *s, evt_type_t type) {
  event_t e = ev(type);
  return session_step(s, &e);
}

//Drives a fresh session all the way to DISPENSING: scan, place cup, settle
static void to_dispensing(session_t *s) {
  session_init(s, 1500, 750);
  event_t t = tag(0x11);
  session_step(s, &t);
  step(s, EVT_CUP_PRESENT);
  step(s, EVT_TIMEOUT);
}

int main(void) {
  session_t s;
  event_t t;

  //IDLE + tag with no cup -> SCANNED with the 10s timer armed
  session_init(&s, 1500, 750);
  t = tag(0x11);
  CHECK(session_step(&s, &t) == ACT_SCANNED);
  CHECK(s.state == ST_SCANNED);
  CHECK(s.timer_ms == SESSION_SCAN_TIMEOUT_MS);
  CHECK(s.uid[0] == 0x11 && s.uid_len == 4);

  //SCANNED + cup shows up -> CUP_CONFIRMED and the 500ms settle timer starts
  CHECK(step(&s, EVT_CUP_PRESENT) == ACT_NONE);
  CHECK(s.state == ST_CUP_CONFIRMED);
  CHECK(s.timer_ms == SESSION_SETTLE_MS);

  //CUP_CONFIRMED + settle timer runs out -> full size pour
  CHECK(step(&s, EVT_TIMEOUT) == ACT_POUR);
  CHECK(s.state == ST_DISPENSING);
  CHECK(s.pour_ms == 1500);
  CHECK(s.timer_ms == TIMER_STOP);

  //DISPENSING + done -> record gets filled in, wait for the cup to leave
  event_t done = { .type = EVT_POUR_DONE, .ms = 1501, .t_us = 99 };
  CHECK(session_step(&s, &done) == ACT_POUR_FINISHED);
  CHECK(s.state == ST_AWAIT_REMOVAL);
  CHECK(s.last.pour_ms == 1501 && !s.last.aborted && !s.last.half);
  CHECK(s.last.uid[0] == 0x11 && s.last.uid_len == 4 && s.last.t_us == 99);

  //a cup left sitting on the sensor never gets poured into twice
  t = tag(0x11);
  CHECK(session_step(&s, &t) == ACT_NONE);
  CHECK(step(&s, EVT_TIMEOUT) == ACT_NONE);
  CHECK(s.state == ST_AWAIT_REMOVAL);

  //AWAIT_REMOVAL + cup lifted -> back to IDLE
  CHECK(step(&s, EVT_CUP_GONE) == ACT_NONE);
  CHECK(s.state == ST_IDLE);

  //a cup already sitting in the bay, then a scan -> still SCANNED, scan always comes first.
  //the stale cup does not count, the person has to lift it and place theirs
  session_init(&s, 1500, 750);
  step(&s, EVT_CUP_PRESENT);
  CHECK(s.state == ST_IDLE);   //a cup by itself does nothing
  t = tag(0x11);
  CHECK(session_step(&s, &t) == ACT_SCANNED);
  CHECK(s.state == ST_SCANNED);
  CHECK(s.timer_ms == SESSION_SCAN_TIMEOUT_MS);
  CHECK(step(&s, EVT_TIMEOUT) == ACT_CANCELLED);   //nobody placed a cup, so it cancels
  CHECK(s.state == ST_IDLE);

  //same start, but the person lifts the stale cup and places theirs -> that confirms
  session_init(&s, 1500, 750);
  step(&s, EVT_CUP_PRESENT);
  t = tag(0x11);
  session_step(&s, &t);
  CHECK(step(&s, EVT_CUP_GONE) == ACT_NONE);
  CHECK(s.state == ST_SCANNED);
  CHECK(step(&s, EVT_CUP_PRESENT) == ACT_NONE);
  CHECK(s.state == ST_CUP_CONFIRMED);
  CHECK(s.timer_ms == SESSION_SETTLE_MS);

  //without a scan nothing pours: a timeout or a button press in IDLE gets ignored
  session_init(&s, 1500, 750);
  CHECK(step(&s, EVT_TIMEOUT) == ACT_NONE);
  CHECK(step(&s, EVT_BUTTON_HALF) == ACT_NONE);
  CHECK(step(&s, EVT_BUTTON_POUR) == ACT_NONE);
  CHECK(s.state == ST_IDLE);

  //SCANNED + nobody places a cup in time -> cancelled, IDLE again
  t = tag(0x11);
  session_step(&s, &t);
  CHECK(step(&s, EVT_TIMEOUT) == ACT_CANCELLED);
  CHECK(s.state == ST_IDLE);
  CHECK(s.timer_ms == TIMER_STOP);

  //SCANNED + a different tag -> the new tag takes over and the timer restarts
  t = tag(0x11);
  session_step(&s, &t);
  t = tag(0xBB);
  CHECK(session_step(&s, &t) == ACT_SCANNED);
  CHECK(s.state == ST_SCANNED);
  CHECK(s.uid[0] == 0xBB);
  CHECK(s.timer_ms == SESSION_SCAN_TIMEOUT_MS);

  //half button flips the size, but only for the session its pressed in
  CHECK(step(&s, EVT_BUTTON_HALF) == ACT_SIZE_CHANGED);
  CHECK(s.half);
  CHECK(s.timer_ms == TIMER_KEEP);   //pressing it does not extend the timeout
  step(&s, EVT_CUP_PRESENT);
  CHECK(step(&s, EVT_TIMEOUT) == ACT_POUR);
  CHECK(s.pour_ms == 750);
  done = (event_t){ .type = EVT_POUR_DONE, .ms = 750 };
  session_step(&s, &done);
  CHECK(s.last.half);
  step(&s, EVT_CUP_GONE);
  t = tag(0x11);
  session_step(&s, &t);
  CHECK(!s.half);   //next session is back to full

  //CUP_CONFIRMED + cup lifted before it settled -> goes back to SCANNED
  session_init(&s, 1500, 750);
  t = tag(0x11);
  session_step(&s, &t);
  step(&s, EVT_CUP_PRESENT);
  CHECK(step(&s, EVT_CUP_GONE) == ACT_NONE);
  CHECK(s.state == ST_SCANNED);
  CHECK(s.timer_ms == SESSION_SCAN_TIMEOUT_MS);

  //cup pulled mid pour -> abort. the pumps report ends the session straight
  //in IDLE because theres no cup left to wait for
  to_dispensing(&s);
  CHECK(step(&s, EVT_CUP_GONE) == ACT_ABORT);
  CHECK(s.state == ST_DISPENSING);
  event_t aborted = { .type = EVT_POUR_ABORTED, .ms = 400 };
  CHECK(session_step(&s, &aborted) == ACT_POUR_FINISHED);
  CHECK(s.last.aborted && s.last.pour_ms == 400);
  CHECK(s.state == ST_IDLE);

  //a scan during a pour gets ignored
  to_dispensing(&s);
  t = tag(0xCC);
  CHECK(session_step(&s, &t) == ACT_NONE);
  CHECK(s.uid[0] == 0x11);

  //a pour longer than 65535ms gets clamped into the 16 bit field
  to_dispensing(&s);
  done = (event_t){ .type = EVT_POUR_DONE, .ms = 70000 };
  session_step(&s, &done);
  CHECK(s.last.pour_ms == UINT16_MAX);

  CHECK_SUMMARY();
}
