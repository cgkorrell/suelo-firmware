#pragma once
#include <Arduino.h>
namespace suelo {
// Called only by a background network task. No insecure fallback.
class HttpsTransport {
public:
  static int request(const char* url, const char* body, String& response, String& location);
};
}
