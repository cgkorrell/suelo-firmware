#pragma once
#include "../Health.h"
namespace suelo { // ExpertPower EP48100 RS485: require verified frame map, addressing and transceiver pinout.
class BatteryDriver {public: Health health; static constexpr bool implemented=false; void update(){} };
}
