# SUELO Firmware — Foundation 0.3.0-rc2
Manual AWG bench qualification candidate. Integrates the supplied ZAFRO reference controller with the existing modular repository. No automatic refrigeration algorithm. Optional Wi-Fi and UTC/NTP stage 1; Sheets and OTA not yet enabled. Keep mains, compressor and actuator power isolated during initial regression; the reference sketch is explicitly labeled disconnected-compressor bench only. A software command or disarm is not a physical safety disconnect. Preserve OEM protection circuitry. Qualify airflow and shutdown before supervised refrigeration.

## Install and build
Merge the supplied update into the existing repository (do not replace `.git`). Arduino IDE sketchbook location remains the repository root, ESP32 core 3.3.0, OneWire 2.3.8, HX711 Arduino Library 0.7.5. Open `apps/AWG1/AWG1.ino` or `apps/AWG2/AWG2.ino`. Select ESP32 Dev Module / correct COM port. Verify first. Serial Monitor **921600 baud**, newline. PowerMonitor still uses 115200 and remains a disabled scaffold. GitHub Actions compiles all three apps; an actual target build and hardware regression are required before live use.

## Connectivity
See [Connectivity stage 2](docs/CONNECTIVITY_STAGE2.md) for persistence, partition settings and bench regression; stage 1 describes the original connection tests.

## Scope
AWG1 and AWG2: JTMP, SHT31, HX711 and ZAFRO interface enabled. AWG1 only: GPIO16 PWM control (raw duty, explicit arm). JFAN, SD and tipping bucket disabled. No light command or direct Auto Humidity selection (UI removed). Factory Auto mode can still be reported or encountered while cycling modes. No direct compressor relay. See [Manual operation](docs/AWG_MANUAL_OPERATION.md), [protocol](docs/ZAFRO_PROTOCOL.md) and [pin maps](docs/PinMaps.md).

## Registry
Existing factory aliases and per-device NVS overrides preserved. Names are physical roles, not discovery order. `inventory` prints ROM and temperature. Warm one probe at a time to identify it. `bind EVAP_INLET 28-XX-XX-XX-XX-XX-XX-XX` (real observed ROM) persists a per-role override, replacing factory aliases for that role. `unbind EVAP_INLET` restores factory aliases. Overrides survive reboot and harness swaps until cleared. Duplicate role readings invalid; no automatic unknown role assignment. JTMP fixed 800 ms nonblocking conversion wait with final readiness and CRC check; 200 ms idle between conversions plus bus scan overhead. HX711 raw available without calibration; grams remain UNCALIBRATED until tare/cal, coefficients stored in per-device NVS after successful standby tare/cal. JFAN deferred.

## Development
Driver uses the tested blocking pulse encoder and ISR edge ring. Paired heartbeat has priority over sensor work; other synchronous operations can still introduce timing jitter. Host tests are not target compilation or hardware validation. See `tests/host/README.md` if present. Do not commit private configuration, credentials or external libraries. CI uses 4 MB / Minimal SPIFFS with OTA and reports binary sizes. See docs/CONNECTIVITY_STAGE2.md.

## rc3 cloud telemetry
See [cloud deployment and test protocol](docs/CLOUD_RC3.md). AWG1/AWG2 serial monitor now uses 115200 baud. Cloud uploads are opt-in per boot, configured through NVS; PowerMonitor is unchanged.

## Build 50005 — 0.5.0-rc1-fix4
See [release notes and bench test protocol](docs/AUTO_RC1_FIX4.md). Expanded temperature settings, calibration offsets, external fan override and HX711 fault containment.
