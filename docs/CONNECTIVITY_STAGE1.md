# Connectivity stage 1 — Wi-Fi and UTC
Base: 22e2a43. No pin-map or ZAFRO driver changes. AWG1 and AWG2 share the new service; PowerMonitor unchanged. No Sheets or OTA yet. This is an unqualified candidate until ESP32 CI and bench tests pass.

## Setup
1. Merge update into repository root. Do not replace .git. Commit/push tracked files and check all three builds.
2. Copy `libraries/SueloCore/src/config/PrivateConfig.example.h` to `PrivateConfig.h` in the same directory. Set WIFI_SSID and WIFI_PASSWORD. Use a 2.4 GHz network. Leave other fields empty. Root example is not read by the library. `.gitignore` already excludes PrivateConfig.h; check GitHub Desktop before committing. Empty SSID leaves radio disabled. Do not paste credentials in logs or chat.
3. Upload AWG1 via USB. This reboots the ESP32, losing volatile HX711 calibration; redo tare/cal before water measurement. Keep compressor/mains actuator power isolated for communications regression; retain OEM protections.
4. Serial 921600, newline. `wifi status`, `time status`, `version`. Wi-Fi should connect; UTC should become valid after NTP. `time sync` schedules a new sync; `wifi reconnect` requests reconnection. Both return immediately, not success confirmation. A disconnected ESP can retain a running UTC clock; ntp_seen and sync_age_ms distinguish recent sync from holdover. No local timezone conversion on device.

## Qualification
- With radio disabled and then enabled, record 2 min of status and compare increments in good/bad/dropped ZAFRO counters and sensor health. No command authorization changes, no compressor powered for this regression. Record any stale or ACK timeout messages.
- With radio connected, verify NTP time against a trusted UTC clock. Confirm no credentials appear in output. Disable access point for 2 minutes and restore it; verify telemetry continues, radio reconnects without reboot, and time recovers. Clock can drift during outage. No cloud data is collected in this stage.
- Test `wifi reconnect` and `time sync`; verify later status. Re-test ZAFRO commands with compressor isolated and valid status. Check `armed`, `fault`, `busy`, ACKs and buffer drops. Repeat with network outage. Stop if timing degrades; physical disconnect remains required.
- Network work runs on a FreeRTOS worker pinned to core 0; main loop receives a copied status snapshot through a length-one queue. This reduces blocking but does not prove timing isolation, since Wi-Fi interrupts and shared resources can still affect GPIO timing. No blocking HTTPS or OTA in this stage.

## Follow-on
Sheets endpoint and authenticated TLS uploads, then OTA. No automatic updates or remote command execution. SD, persistent queues and calibration persistence remain separate tasks. Time sync is unauthenticated SNTP and not a security credential. The age is a 32-bit monotonic counter and wraps after about 49.7 days.
