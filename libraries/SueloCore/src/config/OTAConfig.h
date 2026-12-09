#pragma once
#include <stdint.h>
namespace suelo { namespace OTAConfig {
constexpr char VERSION[]="0.3.0-rc4c-fix1-test";
constexpr uint32_t BUILD=30412;
constexpr uint32_t POLL_MS=60000;
constexpr char BASE_URL[]="https://raw.githubusercontent.com/cgkorrell/suelo-awg-ota/main/";
constexpr uint32_t AUTO_CHECK_MS=5000;
constexpr uint32_t BOOT_HEALTH_MS=30000;
// Automatic installation is opt-in per device.
} }
