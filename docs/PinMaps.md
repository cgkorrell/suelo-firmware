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

## Revised common AWG board — supplied 2026-12-13 (not yet verified as built)

| Function | GPIO |
|---|---:|
| SUP1 hardwired reset | EN (active low via relay) |
| ZAFRO ESP TX / RX | 32 / 35 |
| SD MOSI / CS / MISO / CLK | 23 / 22 / 19 / 18 |
| Exhaust SHT SDA / SCL | 17 / 16 |
| HX711 DT / SCK | 14 / 13 |
| DS18B20 data | 25 in reset-labelled diagram; 4 in alternate diagram — confirm actual wiring |

No AWG external fan PWM, JFAN or intake SHT. Prior as-built maps above apply to the old boards only; confirm physical wiring and exhaust SHT I2C address before operating the new common board.
