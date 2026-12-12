#pragma once
#include <Arduino.h>
inline void esp_fill_random(void* p,size_t n){memset(p,0xa5,n);}
