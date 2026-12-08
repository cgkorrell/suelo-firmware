#pragma once
#include <stdint.h>
namespace suelo { namespace OTAConfig {
constexpr char VERSION[]="0.3.0-rc4b-fix3-test";
constexpr uint32_t BUILD=30409;
constexpr uint32_t POLL_MS=60000;
constexpr char BASE_URL[]="https://raw.githubusercontent.com/cgkorrell/suelo-awg-ota/main/";
// Manual installation only.
} }
