# SUELO 0.5.0-rc1 / build 50001 — supervised autonomous commissioning

Source overlay on 0.4.0-rc3 (40004). Apply at repository root. No pin changes, partition changes, SD format, or credentials changes. This is **supervised bench firmware**, not an unattended deployment release. The target build and physical actuator behavior must be verified. User-observed factory standby on loss of ESP-to-ZAFRO communication is the fallback assumption; it is not a new independently qualified safety interlock.

## Before publishing

1. Copy the overlay into the source repository and push. Confirm all three CI target builds and new policy/driver regression tests pass.
2. Update the existing Google Apps Script deployment with `cloud/Code.gs` (save, run `setup`, Deploy > Manage deployments > edit > New version > Deploy). Preserve URL and key. Receiver remains compatible with old records and its 35 columns. Column AC gains six system-state labels. This update MUST precede autonomous operation; otherwise new-state telemetry will be rejected. Old firmware (<=40004) cannot decode new state codes in unacknowledged SD records; do not downgrade with such a backlog. Preserve the card and use compatible firmware for replay.
3. With ZAFRO in confirmed standby and compressor isolated, publish the CI AWG1 binary/manifest to the existing OTA repository; `ota check`, `ota status`, `ota update`. Do not publish AWG2 until separately commissioned. Verify `diag` shows 50001 and MANUAL, then normal storage/network operation. No OTA is allowed while autonomous controller owns actuators; exit AUTO safely first. Automatic OTA setting remains separate from AUTO water production.

## Commissioning commands

With compressor isolated for initial checks, then only under direct supervision for powered tests, use `zaf arm`, `zaf power on`, `zaf comp inhibit`, waiting for each ACK and confirming status. The native power-on command may allow the factory compressor to start; use the existing isolation for initial verification. Require fresh sensors, known fan, ON, armed, relay reported OFF, inhibited, no pending goal and no OTA/HX job. `auto on` will then own the actuators, choose CONTINUOUS mode and wait at least 200 seconds from confirmed inhibit before release, and honor native lockout. No automatic native power-on from standby is added. Auto enable is deliberately RAM-only; reboot defaults to MANUAL. `auto off` or `stop` while AUTO inhibits the compressor and returns to MANUAL after reported confirmation; fans are retained. In MANUAL, existing `stop` requests standby. Neither is an emergency stop. Use physical isolation if a stop cannot be verified. In a latched fault, `auto off` can acknowledge only after confirmed inhibit/standby; if TX has been muted, isolate compressor and reset. No automatic fault restart.

`diag on` is optional; `diag` includes AUTO state, fault, config, desired fan, qualifying timer and confirmed-off time. `auto status` and `auto config` provide targeted views. Config changes allowed only in manual confirmed off/inhibited state; `auto set KEY VALUE`, `auto save` persists the validated config in NVS, not enablement. Use defaults initially.

| Key | Default | Meaning |
|---|---:|---|
| rh_start | 50 | SHT inlet RH demand starts at or above (%) |
| rh_stop | 45 | Demand ends at or below (%) |
| frost_c | -5 | Strictly below; evaporator inlet |
| frost_s | 120 | Consecutive qualifying duration, samples every 10 s |
| thaw_c | 5 | Strictly above; evaporator inlet |
| thaw_s | 60 | Consecutive qualifying duration |
| max_defrost_s | 1800 | Elapsed from defrost entry; latch fault at expiry |
| hot_c | 75 | Compressor outlet sensor at or above; provisional trip |
| min_off_s | 200 | Minimum confirmed inhibited dwell, in addition to factory lockout |
| earth_low | 40 | Raw GPIO PWM duty (%) |
| earth_med | 70 | Raw GPIO PWM duty (%) |
| earth_high | 100 | Raw GPIO PWM duty (%) |

Frost detection only during reported compressor operation. Any contrary reading resets the duration; stale critical sensor faults instead of counting stale data; a sampling gap >15 s resets continuity. Defrost inhibits compressor and requests internal HIGH, external HIGH. Resume only after thaw threshold/time and minimum off time; if humidity demand ended, remain inhibited. 30 min timeout does not release the compressor. At low ambient temperatures +5 C may be unattainable; verify ice visually and tune under supervision. 75 C refers to our installed COMP_OUTLET sensor, not a manufacturer-approved refrigerant discharge limit. It is a provisional measured-surface commissioning threshold. No adaptive efficiency tuning yet.

Fan hysteresis uses three inlet-air temperature readings 5 s apart; decisions and ordinary dwell at least 15 s. LOW->MED below 17.5 C; MED->HIGH below 16.5 C; HIGH->MED above 16.8 C; MED->LOW above 17.8 C. External PWM tracks the requested ZAFRO speed (not measured airflow). Fault/defrost HIGH overrides ordinary dwell. In thermal/sensor faults, compressor inhibited while native fans stay powered, and external fan commanded HIGH. In a communication fault or when inhibition cannot be confirmed, TX heartbeat can be muted to invoke the observed native standby fallback. Native fan cannot be guaranteed under loss of communications or factory standby; external fan remains commanded HIGH while ESP/fan power available. Failed fan hardware cannot be corrected by software. No bucket-full input in supervisory policy; overflow goes to the tank. Native protections are NOT bypassed. Wi-Fi, NTP, Sheets, SD and uncalibrated HX do not themselves inhibit the compressor.

## Test sequence

- With compressor isolated, verify MANUAL boot, diagnostics, journal, and AUTO enable rejection without confirmed inhibit. Do not leave automatic mode enabled with compressor disconnected during powered startup qualification; reported relay is not physical verification.
- Under direct supervision, establish ON/inhibited/relay OFF, then `auto on`; verify 200 s dwell, native mode CONTINUOUS, fan changes, earth PWM, then release and reported relay. Verify physical operation. Test `auto off` first; confirm compressor actually off and both fans continue. Restart `auto on` only after acknowledged inhibit. No need to change calibration yet.
- Run one natural frost/defrost cycle, observe ice visually and record a `diag` report plus transition messages. If no frost develops, do not artificially ice the evaporator or defeat factory protections. `auto off` if conditions require. Tune thresholds only while manual/inhibited. Use host simulations for timeout/overtemperature initially; do not deliberately overheat equipment.
- Remain supervised until reliable physical start/stop, defrost, native protections and faults are demonstrated. Additional active-OTA, power-loss, long journal/heap/endurance and water metrology qualification remain outstanding.

## Verification and compatibility

Host policy tests, ZAFRO waveform/ACK including mute, journal encoding/replay, SD worker, cloud worker, receiver v1/v2/v3, OTA manifest/eligibility/publication, retry backoff and HTTP body tests pass. These are not a target compile or actual equipment test. `BenchAWG` adapter/FreeRTOS integration requires CI and hardware qualification. State transitions are logged to serial and ordinary one-minute telemetry carries system state; durable separate transition events, measured water rate, automatic restart and energy optimization deferred. No change to OTA transfer mechanism, SD checkpoint format or sensor pin assignments. Config version stored under `awcfg1`. Existing legacy state codes 0–3 retained.
