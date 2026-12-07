#pragma once
#include <stdint.h>
namespace suelo { namespace OTAConfig {
constexpr char VERSION[]="0.3.0-rc4a";
constexpr uint32_t BUILD=30401;
constexpr uint32_t POLL_MS=60000;
constexpr char BASE_URL[]="https://raw.githubusercontent.com/cgkorrell/suelo-awg-ota/main/";
// Detection only. No flash-write API is present in rc4a.
} }
