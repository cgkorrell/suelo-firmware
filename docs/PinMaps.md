# As-built pin maps — 2026-12-04
These maps supersede proposed designs. Signal TX/RX names here are from the ESP perspective, consistent with the supplied working ZAFRO controller sketch.

| Function | AWG1 GPIO | AWG2 GPIO | Connection |
|---|---:|---:|---|
| JTMP DS18B20 data | 25 | 25 | JTMP8 |
| ZAFRO ESP TX | 32 | 32 | ADuMB1-B0 / JZAF4 (historical label ZafroMainTx) |
| ZAFRO ESP RX | 35 | 35 | ADuMA0-A1 / JZAF5 (historical label ZafroMainRx) |
| HX711 data | 36 | 36 | JTMP4 |
| I2C SCL | 22 | 22 | JSHT1 & JSHT7 |
| I2C SDA | 21 | 21 | JSHT2 & JSHT8 |
| JFAN DS18B20 | 19 (disabled) | Not wired | JFAN6; 2.2 kΩ AWG1 pull-up |
| HX711 SCK | 18 | 18 | JTMP2 |
| Fan PWM | 16 | Not wired | 1 kΩ to Q1 base |

No SD reader installed, no tipping bucket pin confirmed in latest as-built list, no direct compressor relay or UI selection relay. Disabled pins are -1 in the apps. AWG2 has no independent PWM fan circuit; factory fan commands remain available. Confirm physical direction of isolators against prior tested wiring before connecting powered equipment.

## PowerMonitor (unchanged; disabled scaffold)
Nov 29 provisional: SD CS13 SCK18 MOSI23 MISO19; Victron SE26 SW16. Earlier Nov 16 SE26 SW27, battery RX16 TX17 conflict with SW16. BMS and Zeta pins unresolved. Do not activate until confirmed. Hardware: two Victron SmartSolar MPPT 250/60-Tr, two ExpertPower EP48100 batteries, one Zetawale 2500W 48V inverter (historical models).

## Common AWG rev2 board — user-supplied final drawing, 2026-12-14

| Function | GPIO |
|---|---:|
| SUP1 hardwired reset | EN (active low via relay) |
| ZAFRO ESP TX / RX | 32 / 35 |
| SD MOSI / CS / MISO / CLK | 23 / 22 / 19 / 18 |
| Exhaust SHT SDA / SCL | 17 / 16 |
| HX711 DT / SCK | 14 / 13 |
| DS18B20 data | 25 (4.7 kΩ pull-up shown) |

No AWG external fan PWM, JFAN or intake SHT. Prior maps above apply to the old boards only. Both rev2 boards are assembled and individually tested per user; pin assignments confirmed from final supplied drawing, not yet verified with integrated firmware. Exhaust SHT address not shown; verify 0x44/0x45 during initialization. RESET pin 2 COM/GND, pin 1 NO/EN.

## SUP1(r2) — as built and individually bench-tested, 2026-12-14

Supersedes all earlier SUP1 pin proposals and the r1 relay pin map. Do not flash r1 firmware on r2: GPIO21 is now fan PWM.

| Function | GPIO |
|---|---:|
| Earth tube DS18B20 1-Wire | 4 |
| Earth tube fan PWM | 21 |
| Plenum SHT31 SDA / SCL | 17 / 16 |
| Relay IN1 / IN2 | 25 / 26 |
| Relay NC1 / NC2 feedback | 32 / 33 |
| SD CS / MOSI / CLK / MISO | 22 / 23 / 18 / 19 |

- Fan driver: existing two-transistor circuit and AC Infinity fan, tested; stops when ESP32 loses power. Operational default OFF; useful range OFF or 50–100%. Reuse working PWM polarity, not the temporary sketch's full-speed end state.
- DS18B20: 2.2 kΩ pull-up. Detected ROMs `28-AC-FC-D2-00-00-00-BE`, `28-A2-B7-1A-00-00-00-11`, `28-46-8B-1A-00-00-00-41`. Physical role assignments not yet specified. Three probes spliced in parallel along 150 ft CAT5 (user confirmed Dec 14). Intermittent readings; 80201 isolates unavailable probes and earth120 returned 14.81 C. Gradient monitoring optional; defer bus improvements to field work.
- SHT31: SDA GPIO17, SCL GPIO16, address 0x44. Dec 15 as-built: one external 2.2 kΩ pull-up from each signal (SDA and SCL) to 3.3 V, replacement sensor at 0x44; stable integrated 80301 readings after adding pull-ups. Original module unreliable at 0x45. Earlier SCL/SDA order was incorrect. Retry initialization if absent.
- Relays: active HIGH; NC feedback LOW resting, HIGH actuated, 10 kΩ pull-ups to 3.3 V. Twenty alternating 500 ms actuations and all 22 feedback checks passed. Actual NO-to-EN resets and physical AWG channel mapping still to be verified. Retain existing bounded reset pulse.
- SD: 3.3 V reader, 10 kΩ MISO pull-up to 3.3 V, SPI 4 MHz. Previously tested 32 GB SDHC, repaired CLK connection. Dec 15 installed 128 GB SDXC reformatted FAT32 (32 KiB clusters, SUP1); after reboot integrated 80301 reported 14 successful mount/append operations and zero failures. Pre-reboot failure cause uncertain. Reuse existing logging, no temporary SD diagnostics.
- Differential pressure sensor deferred; report unavailable, no feedback control yet.

Standalone hardware testing complete; integrated firmware and actual AWG resets not yet tested.
