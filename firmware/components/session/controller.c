#include "controller.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "events.h"
#include "pump.h"
#include "session.h"

static const char *TAG = "ctrl";

static controller_hooks_t s_hooks;

static void cue(cue_t c) {
  if (s_hooks.cue) {
    s_hooks.cue(c);
  }
}

//Ticks left until the deadline, never negative. Subtract first in unsigned
//math and then read it as signed, so it still works when the tick counter wraps
static TickType_t ticks_until(TickType_t deadline) {
  int32_t left = (int32_t)(deadline - xTaskGetTickCount());
  return left > 0 ? (TickType_t)left : 0;
}

static void controller_task(void *arg) {
  session_t  s;
  bool       timed = false;
  TickType_t deadline = 0;
  bool       holding = false;   //am i holding the busy mutex right now?

  session_init(&s, POUR_FULL_MS, POUR_HALF_MS);

  for (;;) {
    //sit here until an event comes in or the session timer runs out, whichever is first.
    //the queue wait timing out IS the timeout event, no extra timer object needed
    event_t e;
    if (!events_wait(&e, timed ? ticks_until(deadline) : portMAX_DELAY)) {
      e = (event_t){ .type = EVT_TIMEOUT };
      timed = false;
    }

    //a session can only start if no firmware update is running
    if (s.state == ST_IDLE && e.type == EVT_TAG && s_hooks.busy && !holding) {
      if (xSemaphoreTake(s_hooks.busy, 0) != pdTRUE) {
        ESP_LOGW(TAG, "update in progress, scan refused");
        cue(CUE_ERROR);
        continue;
      }
      holding = true;
    }

    session_state_t before = s.state;
    action_t act = session_step(&s, &e);

    if (s.timer_ms > 0) {
      timed = true;
      deadline = xTaskGetTickCount() + pdMS_TO_TICKS(s.timer_ms);
    } else if (s.timer_ms == TIMER_STOP) {
      timed = false;
    }

    switch (act) {
      case ACT_SCANNED:
        cue(CUE_SCANNED);
        break;
      case ACT_SIZE_CHANGED:
        ESP_LOGI(TAG, "size: %s", s.half ? "half" : "full");
        cue(CUE_SIZE_CHANGED);
        break;
      case ACT_CANCELLED:
        cue(CUE_CANCELLED);
        break;
      case ACT_POUR:
        if (pump_request(s.pour_ms)) {
          cue(CUE_POURING);
        } else {
          ESP_LOGE(TAG, "pump refused the pour");
        }
        break;
      case ACT_ABORT:
        pump_abort();
        break;
      case ACT_POUR_FINISHED:
        ESP_LOGI(TAG, "pour finished: %u ms%s%s", s.last.pour_ms,
                 s.last.half ? ", half" : "", s.last.aborted ? ", ABORTED" : "");
        //the hook has to use a zero timeout, logging never gets to delay the controller
        if (s_hooks.log && !s_hooks.log(&s.last)) {
          ESP_LOGW(TAG, "log queue full, record dropped");
        }
        cue(s.last.aborted ? CUE_ERROR : CUE_DONE);
        break;
      case ACT_NONE:
        break;
    }

    if (s.state != before) {
      ESP_LOGI(TAG, "%s -> %s", session_state_str(before), session_state_str(s.state));
    }

    //back in IDLE, so a firmware update is allowed to run again
    if (s.state == ST_IDLE && holding) {
      xSemaphoreGive(s_hooks.busy);
      holding = false;
    }
  }
}

void controller_start(const controller_hooks_t *hooks) {
  if (hooks) {
    s_hooks = *hooks;
  }
  //core 1, priority 8. the pump (10) is above me, sensor (5) and NFC (4) are below
  xTaskCreatePinnedToCore(controller_task, "ctrl", 4096, NULL, 8, NULL, 1);
}
