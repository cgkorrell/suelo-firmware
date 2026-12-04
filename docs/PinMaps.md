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
