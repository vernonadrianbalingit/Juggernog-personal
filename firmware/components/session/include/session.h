#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "events_types.h"

//The session state machine as a pure function: event goes in, action comes out.
//No FreeRTOS and no hardware in here, so every row of the transition table
//is a unit test that runs on my mac

#define SESSION_SCAN_TIMEOUT_MS 10000   //scanned, waiting for a cup to show up
#define SESSION_SETTLE_MS       500     //cup seen, give it time to stop moving

typedef enum {
  ST_IDLE,
  ST_SCANNED,         //tag read, waiting for the cup to be placed (scan always comes first)
  ST_CUP_CONFIRMED,   //got the tag and the cup, waiting for it to settle
  ST_DISPENSING,      //pump is running
  ST_AWAIT_REMOVAL,   //pour is over, cup is still sitting there
} session_state_t;

typedef enum {
  ACT_NONE,
  ACT_SCANNED,        //a tag got accepted
  ACT_SIZE_CHANGED,   //half / full got toggled
  ACT_CANCELLED,      //nobody placed a cup in time
  ACT_POUR,           //run the pump, s->pour_ms says how long
  ACT_ABORT,          //stop the pump right now
  ACT_POUR_FINISHED,  //the record to log is in s->last
} action_t;

#define TIMER_KEEP (-1)   //leave whatever timer is running alone
#define TIMER_STOP 0      //cancel it

typedef struct {
  session_state_t state;
  bool     cup;                 //what the sensor task told me last
  bool     half;                //half shot picked for this session
  uint8_t  uid[UID_MAX_LEN];
  uint8_t  uid_len;
  uint32_t full_ms;
  uint32_t half_ms;

  //Outputs of session_step(), only valid until the next call:
  int32_t       timer_ms;       //TIMER_KEEP, TIMER_STOP, or how many ms to arm
  uint32_t      pour_ms;        //goes with ACT_POUR
  pour_record_t last;           //goes with ACT_POUR_FINISHED
} session_t;

void        session_init(session_t *s, uint32_t full_ms, uint32_t half_ms);
action_t    session_step(session_t *s, const event_t *e);
const char *session_state_str(session_state_t st);
