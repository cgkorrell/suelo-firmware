#pragma once
#include "../Health.h"
namespace suelo { // SmartSolar VE.Direct: require verified RX pins and interface; implement checksum validated text parser next.
class VictronDriver {public: Health health; static constexpr bool implemented=false; void update(){} };
}
