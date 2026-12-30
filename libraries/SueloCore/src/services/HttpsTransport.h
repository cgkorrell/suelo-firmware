#pragma once
#include <Arduino.h>
namespace suelo {
// Called only by a background network task. Explicit roots authenticate OTA; null roots select experimental Sheets TLS without server authentication.
class HttpsTransport {
public:
  static bool begin();
  static bool tryAcquire();
  // MQTT owns TLS memory until its client has stopped; SD retains its existing lease.
  static bool tryAcquireMqtt();
  static bool mqttPauseRequested();
  static void mqttReleased();
  static bool tryAcquireStorage(bool releaseMqtt=false);
  // Explicit AWG OTA wins over new SD mount requests; never abort an active job.
  static void setOtaPriority(bool on);
  static bool otaPriority();
  static void storageWaiting(bool waiting);
  static void release();
  // Caller holds shared network lease for complete logical transaction.
  static int request(const char* url, const char* body, String& response, String& location, const char* roots=nullptr, size_t limit=159);
};
}
