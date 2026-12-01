#pragma once
#include <stdbool.h>

//Driver: one distance reading. Only call this from the sensor task
void hcsr04_init(void);           //needs the GPIO ISR service, so after buttons_init()
bool hcsr04_read_cm(float *cm);   //false = no echo came back or out of range

//Task: sends a ping every 60 ms, posts EVT_CUP_PRESENT / EVT_CUP_GONE when the cup state flips
void sensor_task_start(void);
