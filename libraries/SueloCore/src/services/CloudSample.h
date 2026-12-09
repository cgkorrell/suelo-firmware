#pragma once
#include <stdint.h>
namespace suelo {
// Immutable acquisition identity, including provenance from the collecting firmware.
// Values: same order as legacy Sheets fields; NaN means unavailable.
struct CloudSample {
 char recordId[48];
 char utc[25];
 char firmware[40];
 uint64_t uptime;
 uint32_t build;
 float values[23];
 uint8_t systemState,otaState,timeQuality; // 0=unknown, 1=valid UTC, 2=holdover
};
}
