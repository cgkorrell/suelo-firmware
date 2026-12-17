# SUELO firmware command reference
Updated 2026-12-17. AWG1/AWG2 0.8.7 (80701; bench validation pending), SUP1 0.8.3 (80301), HMI1 0.2.3 (20301). AWG/SUP lists from actual device help; HMI from branch source. USB 115200, newline. Alternatives separated by |; substitute uppercase placeholders. Never commit credentials. Update this file with any command changes in the same firmware commit. Serial commands are not automatically MQTT-authorized.

## AWG1 / AWG2
Normal: `help`, `status`, `diag [on/off]`, `log quiet/normal/debug`, `inventory`, `telemetry on/off`, `telemetry interval SECONDS`, `start`, `stop`, `reboot`, `reset`, `memory`, `version`.
Automation: `auto on/off/status/config/limits/save`, `auto set KEY VALUE`, `auto fan low/med/high/reset`, `auto drain [on/off]`, `auto defrost`.
Sensors: `sensor offset ROLE VALUE`, `sensor offsets`, `sensor save`, `bind ROLE ROM`, `unbind ROLE`, `tare`, `cal GRAMS`, `hx status`, `hx clear`. Tare/cal require confirmed standby; stop and wait for post-run.
Network: `mqtt status`, `mqtt configure USER PASSWORD`, `mqtt clear`, `mqtt off`; configure/clear local standby, reboot to apply. `wifi status`, `wifi reconnect`, `wifi ssid VALUE`, `wifi password VALUE`, `wifi save`, `wifi clear`; save/clear confirmed standby, USB EN reset to apply. `time status`, `time sync`.
LAN: `health peer IP KEY`, `health status`, `health clear`, `lan peer IP KEY`, `lan status`, `lan clear` (local standby for configuration).
Storage: `sd status/info/mount/unmount/test/files/stress/on/off`, `sync status`, `sync now`, `sheets status/url VALUE/key VALUE/save/on/off/test`. Sheets off does not stop SD logging.
OTA: `ota status/check/update/cancel/acknowledge`, `ota event clear`; on demand only.
Native maintenance: `zaf arm/disarm/status/stats`, `zaf raw on/off`, `zaf power on/off/toggle`, `zaf comp inhibit/release`, `zaf fan low/med/high/cycle`, `zaf mode dry/basement/living/continuous/cycle`. Prefer start/stop; preserve native protection.
Physically isolated bench ONLY: `bench reboot`, `bench wifi save`, `bench lan peer IP KEY`, `bench health peer IP KEY` (or clear). Disconnect ZAFRO and disable SUP recovery.

## SUP1
`help`, `version`, `status`, `diag`, `memory`, `reboot`.
Network: `wifi ssid VALUE`, `wifi password VALUE`, `mqtt host VALUE`, `mqtt user VALUE`, `mqtt password VALUE`, `config save/cancel/clear` (reboot applies), `maintenance on/off`.
Peers: `lan peer IP KEY`, `lan clear/status` (local HMI only, policy off/disarmed); `health awg1/awg2 IP KEY`, `health clear awg1/awg2`, `health status`.
Schedule: `schedule off/0/1/2/auto/status`, `schedule limits MIN_C MIN_RH SOC1 SOC2 SOLAR1_W SOLAR2_W`, `schedule sim SOC SOLAR_W LOAD_W` (USB only), `schedule sim off`. Simulated power is not live data.
Reset maintenance: `arm`, `disarm`, `reset awg1/awg2`, `remote on/off`, `policy off/awg1/awg2/both`, `policy status`, `fault clear/status`, `recovery on/off/status`, `watchdog status`. Keep recovery off unless intentionally commissioned. AWG1/both authorization local only; MQTT disarm current boot only.
`fan duty 0/50..100`, `fan status`, `sensors status/inventory`, `sd on/off/status`, `ota status/check/update/acknowledge`.

## HMI1
`help`, `version`, `diag`, `status`, `memory`, `reboot`.
`wifi ssid VALUE`, `wifi password VALUE`, `mqtt host VALUE`, `mqtt user VALUE`, `mqtt password VALUE`, `config save`, `mqtt on/off`.
`ota status/check/update/on/off/auto on/auto off/acknowledge`.
`brightness 10-100`, `sleep 0-3600`, `language en/es`, `rotation 1/3`, `rotation status`, `touch cal`, `touch status`.
`lan SUP1/AWG1/AWG2/PMON IP KEY`, `lan clear DEVICE`. Read-only equipment interface; no equipment commands. MQTT accepts only diag, ota status, ota check, ota update addressed to HMI1.

## Remote operation
MQTTX topics suelo/rancho/DEVICE/cmd (lowercase device), QoS 1, retain OFF. Read status/diag/availability/event as authorized. AWG and SUP state-changing remote commands require existing authorization/token semantics; do not assume serial syntax works remotely. Exact current remote allowlists still need reconciliation with source. No firmware release or deployment implied by this documentation.
