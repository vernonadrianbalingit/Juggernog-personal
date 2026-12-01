#pragma once
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "events_types.h"

//Optional connections to the rest of the system. Any field can be NULL,
//so the controller gets written once and later milestones just plug in
typedef struct {
  void (*cue)(cue_t c);                   //UI task, comes in milestone 6
  bool (*log)(const pour_record_t *rec);  //uplink task, comes in milestone 5
  SemaphoreHandle_t busy;                 //pour / OTA lock, comes in milestone 6
} controller_hooks_t;

//Starts the controller task. nothing else reads the event queue and nothing else
//calls pump_request() or pump_abort(). hooks can be NULL
void controller_start(const controller_hooks_t *hooks);
