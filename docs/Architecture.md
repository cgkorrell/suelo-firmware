# Site architecture — agreed 2026-12-13

Experimental field system; prioritize water per kWh and reliable low-cost operation. This is the agreed target, not a statement of deployed functionality.

| Device | Responsibility |
|---|---|
| AWG1 / AWG2 | Identical PCB and one compiled AWG image; persistent per-device identity, calibration and credentials. One exhaust SHT, local evaporator/compressor sensors, HX711, ZAFRO protocol, internal fan, compressor timing/protection, defrost and drainage, USB, MQTT, SD/Sheets and on-demand OTA. |
| SUP1 | Plenum intake SHT, earth-tube temperatures, earth-tube fan PWM, future pressure input, ambient/power scheduling for zero/one/two AWGs, independent hardwired EN resets. |
| PMON | Acquire and report actual power measurements locally; explicitly labelled simulation for development only. |
| HMI1 | Local operator interface. |
| MQTTX | Independent remote human access; not the site control bus. |

## Control boundary

SUP1 sends explicit start/stop requests over existing authenticated local Wi-Fi; AWG owns equipment actuation and may accept, wait or decline. Start requests to two units are separated by 10 seconds, not compressor start grants. No new leases, synchronization, broker or cloud requirement. Native ZAFRO heartbeat, confirmed goals, compressor off dwell, local thermal protection and recovery remain. Stop and start are idempotent; direct USB/MQTT remain independent. Proposed scheduling rule: only send commands on a changed scheduling decision, so a manual command is not immediately overridden. Production heartbeat states include READY, STARTING, ON, STOPPING, STANDBY and UNAVAILABLE; HMI displays ON as RUNNING. STARTING acknowledges acceptance even during native restart permission delay; STOPPING acknowledges the post-run/native shutdown sequence. SUP1 confirms against a later signed heartbeat and retries at most twice with fresh challenges over about 20 s, logging unconfirmed requests through its existing event channel and SD log. No ongoing command lease. Keep reset-safety health semantics separate from production status.

Remove AWG intake humidity/temperature demand entirely; do not replace with exhaust-based demand. Internal fan speed initially uses a fixed setting/operator override rather than intake-temperature sampling; exact default to be confirmed during integration. Preserve defrost and drainage. Move earth sensing and external PWM to SUP1. Exhaust SHT supplies measurement only. Use missing/null values for removed sensor fields while retaining existing telemetry schema until HMI/dashboard migration.

## Implementation baseline

Main 080415f; AWG candidate 4f475e6 (0.7.6 build 70601, core 0.9.6), nine commits ahead of main with no divergence. Continue the MQTT candidate, not the older main controller. Candidate is compiled and partly bench-tested, not field-tested. AWG1 and AWG2 installed versions differ. Do not deploy an intermediate development build.

Drivers own hardware and current readings; network/storage worker tasks and the native heartbeat pairing remain as implemented. No new services. Reuse per-device NVS namespaces and OTA target paths; compile once, package the identical image for both targets via the existing immutable-artifact workflow. See PinMaps.md and ENGINEERING_BACKLOG.md.
