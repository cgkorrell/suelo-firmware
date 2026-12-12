#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
inline uint32_t millis(){return 1000;}
struct SerialMock {template<typename... Args> void printf(const char*,Args...) {}};inline SerialMock Serial;
