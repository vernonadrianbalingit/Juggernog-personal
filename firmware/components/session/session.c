#include "session.h"
#include <string.h>

void session_init(session_t *s, uint32_t full_ms, uint32_t half_ms) {
  memset(s, 0, sizeof *s);
  s->state    = ST_IDLE;
  s->full_ms  = full_ms;
  s->half_ms  = half_ms;
  s->timer_ms = TIMER_KEEP;
}

static void take_uid(session_t *s, const event_t *e) {
  uint8_t n = e->uid_len > UID_MAX_LEN ? UID_MAX_LEN : e->uid_len;   //never trust a length
  memset(s->uid, 0, sizeof s->uid);
  memcpy(s->uid, e->uid, n);
  s->uid_len = n;
}

action_t session_step(session_t *s, const event_t *e) {
  s->timer_ms = TIMER_KEEP;

  //cup presence gets tracked no matter what state im in
  if (e->type == EVT_CUP_PRESENT) {
    s->cup = true;
  } else if (e->type == EVT_CUP_GONE) {
    s->cup = false;
  }

  switch (s->state) {
    case ST_IDLE:
      if (e->type == EVT_TAG) {
        take_uid(s, e);
        s->half = false;
        //scan first, always. the tag is on the bottom of the cup so the cup cant
        //be in the bay yet. if some other cup is already sitting there, the person
        //has to lift it and place theirs, and that fresh PRESENT edge is what confirms
        s->state = ST_SCANNED;
        s->timer_ms = SESSION_SCAN_TIMEOUT_MS;
        return ACT_SCANNED;
      }
      break;

    case ST_SCANNED:
      switch (e->type) {
        case EVT_CUP_PRESENT:
          s->state = ST_CUP_CONFIRMED;
          s->timer_ms = SESSION_SETTLE_MS;
          break;
        case EVT_BUTTON_HALF:
          s->half = !s->half;
          return ACT_SIZE_CHANGED;   //TIMER_KEEP on purpose, the button cant extend the 10s
        case EVT_TAG:                //a different tag got scanned, that person takes over
          take_uid(s, e);
          s->half = false;
          s->timer_ms = SESSION_SCAN_TIMEOUT_MS;
          return ACT_SCANNED;
        case EVT_TIMEOUT:
          s->state = ST_IDLE;
          s->timer_ms = TIMER_STOP;
          return ACT_CANCELLED;
        default:
          break;
      }
      break;

    case ST_CUP_CONFIRMED:
      switch (e->type) {
        case EVT_TIMEOUT:            //settle time is up, go
          s->state = ST_DISPENSING;
          s->timer_ms = TIMER_STOP;
          s->pour_ms = s->half ? s->half_ms : s->full_ms;
          return ACT_POUR;
        case EVT_CUP_GONE:           //wobble, cup lifted before it settled
          s->state = ST_SCANNED;
          s->timer_ms = SESSION_SCAN_TIMEOUT_MS;
          break;
        case EVT_BUTTON_HALF:
          s->half = !s->half;
          return ACT_SIZE_CHANGED;
        default:
          break;
      }
      break;

    case ST_DISPENSING:
      switch (e->type) {
        case EVT_CUP_GONE:
          return ACT_ABORT;          //stay here, the pump still has to report back
        case EVT_POUR_DONE:
        case EVT_POUR_ABORTED:
          memcpy(s->last.uid, s->uid, sizeof s->last.uid);
          s->last.uid_len = s->uid_len;
          s->last.pour_ms = e->ms > UINT16_MAX ? UINT16_MAX : (uint16_t)e->ms;   //clamp to the 16 bit field
          s->last.half    = s->half;
          s->last.aborted = (e->type == EVT_POUR_ABORTED);
          s->last.t_us    = e->t_us;
          //if the cup already left theres nothing to wait for
          s->state = s->cup ? ST_AWAIT_REMOVAL : ST_IDLE;
          return ACT_POUR_FINISHED;
        default:
          break;
      }
      break;

    case ST_AWAIT_REMOVAL:           //ignores scans and timeouts, so no double pour
      if (e->type == EVT_CUP_GONE) {
        s->state = ST_IDLE;
      }
      break;
  }
  return ACT_NONE;
}

const char *session_state_str(session_state_t st) {
  switch (st) {
    case ST_IDLE:          return "IDLE";
    case ST_SCANNED:       return "SCANNED";
    case ST_CUP_CONFIRMED: return "CUP_CONFIRMED";
    case ST_DISPENSING:    return "DISPENSING";
    case ST_AWAIT_REMOVAL: return "AWAIT_REMOVAL";
  }
  return "?";
}
