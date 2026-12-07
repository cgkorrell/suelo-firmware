#pragma once
#include <stdint.h>
#include <stddef.h>
namespace suelo {
struct OtaManifest {
  char target[16]{},version[40]{},file[96]{},sha256[65]{};
  uint32_t build=0,size=0;
};
// Strict, bounded text parser. No dynamic allocation or Arduino dependency.
bool parseOtaManifest(const char* text,size_t len,const char* target,uint32_t slot,OtaManifest& out);
}
