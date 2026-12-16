# ZAFRO passive monitor 0.1.1 — research only

AWG1 remains the only active native controller. Use a spare classic ESP32, powered by its own USB. With equipment power disconnected, connect **only on the verified isolated ESP32 side**:

| AWG1 | Monitor |
|---|---|
| GPIO32 TX | GPIO34 input |
| GPIO35 RX | GPIO35 input |
| ESP GND | ESP GND |

No VCC link, no appliance-side ground, no TX output from monitor. Do not use AWG2's production firmware as a monitor. Flash the standalone sketch on the spare only. Use Arduino ESP32 core 3.3.0, board ESP32 Dev Module, serial 115200 8N1. Save continuous serial output to a PC file (not a scope screenshot). Capture ordinary operation and, if it occurs under supervision, the unexpected native standby and recovery. Keep AWG1's serial output as a separate log. Compare zaf stats at beginning/end. No need to enable AWG1 raw logging.

Monitor time is independent 64-bit microsecond uptime. TX and RX timestamps share that time base; output order may differ from actual start order because completion occurs later. Every completed frame reports start/end, previous gap, edge count, max pulse, strict decode result and valid bytes. All TX and rejected RX include individual pulse widths and levels. Heartbeats include actual start-to-start interval. POWER_CHANGE reports raw native power byte. INPUTS reports cumulative raw edge counts and instantaneous GPIO levels even if no frames decode. INPUTS/SUMMARY every 5 seconds for the first minute, then every minute. Any monitor_lost means the affected capture is incomplete. Like operational decoder, splits at 12 ms; raw fragment timestamps permit measuring the separation independently. This is a digital threshold measurement on the ESP side only, not an analog or appliance-side measurement.

Goal: determine whether TX heartbeat timing or content fails before unexpected OFF, whether malformed RX frames are also visible independently, and measure the gap and pulse pattern around 108+184 fragments. Do not relax protocol checksum or pulse requirements without evidence. Keep this branch separate from operational firmware. No OTA publication. This monitor is a bench diagnostic candidate, not field firmware.
