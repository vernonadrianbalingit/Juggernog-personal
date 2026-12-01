#pragma once 
#include <stdbool.h>
#include <stdint.h> 

//Plain data types shared by every task, NO FreeRTOS yet
//session logic that uses these types will compoile on the mac too for tests 

#define UID_MAX_LEN 7 

typedef enum {
  EVT_BUTTON_POUR, //pour button pressed
  EVT_BUTTON_HALF, //half button pressed, toggles the size
  EVT_CUP_PRESENT, //from the sensor task, a cup just showed up 
  EVT_CUP_GONE, //from the sensor task, the cup is gone 
  EVT_TAG, //from the NFC task, a tag i havent seen yet got scanned (fills uid and uid_len)
  EVT_POUR_DONE, //from the pump task, the pour finished on its own (fills ms) 
  EVT_POUR_ABORTED, //from the pump task, the pour got stopped early (fills ms) 
  EVT_TIMEOUT, //not a real input, the controller makes this one when its wait runs out
} evt_type_t;

typedef struct { 
  evt_type_t type;
  int64_t t_us; //esp_timer_get_time() when it happend
  uint32_t ms; //for EVT_POUR_*, how long the pump was actually on 
  uint8_t uid[UID_MAX_LEN]; //only used by EVT_TAG 
  uint8_t uid_len; //only used by EVT_TAG, its 4 or 7 
} event_t;

//the cues the UI task knows how to show or play 
typedef enum { 
  CUE_SCANNED,
  CUE_CANCELLED,
  CUE_SIZE_CHANGED,
  CUE_POURING,
  CUE_DONE,
  CUE_ERROR,
}cue_t;

//one pour thats done, this is what gets passed to the uplink task to log 
typedef struct { 
  uint8_t uid[UID_MAX_LEN];
  uint8_t uid_len;
  uint16_t pour_ms;
  bool half; 
  bool aborted;
  int64_t t_us; //when did the pour end 
} pour_record_t;