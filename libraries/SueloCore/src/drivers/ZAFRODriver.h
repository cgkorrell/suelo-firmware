#pragma once
#include "../Health.h"
namespace suelo { // Import validated pulse-distance implementation; no TX in this build.
class ZAFRODriver {public: Health health; static constexpr bool implemented=false; void update(){} };
}
