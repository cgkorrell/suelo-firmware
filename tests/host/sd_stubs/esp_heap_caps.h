#pragma once
#include <cstdint>
constexpr uint32_t MALLOC_CAP_INTERNAL=1U,MALLOC_CAP_8BIT=2U;
inline uint32_t heap_caps_get_free_size(uint32_t){return 60000;}
inline uint32_t heap_caps_get_largest_free_block(uint32_t){return 24000;}
