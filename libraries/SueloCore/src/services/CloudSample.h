#pragma once
#include <stdint.h>
namespace suelo {
// SUP1 only: tagged equipment row uses the existing reserved systemState slot.
constexpr uint8_t SUP1_EQUIPMENT_SAMPLE=10;
// Immutable acquisition identity, including provenance from the collecting firmware.
// Values: AWG legacy Sheets order, or SUP1 site order defined in SupSite.h and cloud/Code.gs; NaN means unavailable.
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
