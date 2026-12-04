#pragma once
#include "events_types.h"

//The leds and the buzzer. The controller hands a cue over and moves on,
//this task is the one that shows it and plays the jingle

void ui_start(void); //call before controller_start()
void ui_cue(cue_t c); //never blocks, if the queue is full the cue gets dropped
