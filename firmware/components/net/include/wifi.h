#pragma once 
#include <stdbool.h> 

#ifdef __cplusplus
extern "C" { 
#endif

void wifi_start(void); //returns at once; connects and reconnects in background
bool wifi_is_up(void); //true while we hold IP address
void wifi_wait_up(void); //blocks the calling task until we do

#ifdef __cplusplus
}
#endif