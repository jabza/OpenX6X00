#pragma once
#include_next "radio.h"
bool radio_get_ptt(void);
static inline uint32_t radio_ptt_count(void) { return 0; }
int32_t radio_tx_freq(void);
static inline void radio_usb_to_cat(void) {}
