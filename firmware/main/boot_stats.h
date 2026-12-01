#pragma once
#include <stdint.h>

//Prints why the chip reset, and counts brownouts in memory that lives through a reset
void     boot_stats_log(void);
uint32_t boot_stats_brownouts(void);
