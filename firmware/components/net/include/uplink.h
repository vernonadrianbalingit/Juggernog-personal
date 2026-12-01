#pragma once
#include <stdbool.h>
#include "events_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Starts the task that delivers pour records to the server. Called after wifi_start().
void uplink_start(void);

// Hands a record to the uplink task. Never blocks: returns false if the
// queue is full and the record was dropped.
bool uplink_log(const pour_record_t *rec);

#ifdef __cplusplus
}
#endif