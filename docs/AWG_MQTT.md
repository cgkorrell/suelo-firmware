# AWG direct MQTT — 0.8.9 / 80901 source candidate (December 20, 2026)

This is the current **source behavior**, not yet deployed to the two ESP32s. Earlier notes below are historical and token-based instructions apply **only** to installed versions 0.8.7/0.8.8.

Both AWGs use the identical compiled firmware and retain their own NVS device identity, Wi-Fi/MQTT credentials, HX calibration and accounting. From AWG 0.8.15 / 81501, MQTT uses the existing EMQX TLS port 8883 with username/password but deliberately skips server certificate verification and does not wait for NTP; interception or server impersonation can expose credentials and commands. Historical TLS certificate instructions below apply to older builds; rotating command tokens and the separate MQTT command whitelist were removed. USB and MQTT send the same exact command lines to the same dispatcher, retaining the same local/native equipment protections.

- Subscribe to `suelo/rancho/awg1/#` or `suelo/rancho/awg2/#`.
- Publish a plain UTF-8 command (e.g. `stop`, `start`, `diag`, `ota check`, `ota update`, `water status`) to `suelo/rancho/awg2/cmd` (or awg1). QoS 1, **retain false**. No token.
- `/status` is a retained, roughly five-second human operational summary: operating state, compressor/fan, exhaust/evaporator/compressor temperatures, reservoir water, production, transfer, rate and operating time.
- `/response` contains USB-style command responses in ordered non-retained chunks. `diag` sends its engineering report through `/diag`, also in chunks. `/event` announces queue/dispatch outcomes. `/availability` is the MQTT online/offline indicator.
- `water seed 23697` on **AWG2 only**, while in manual standby, initializes previously collected and emptied water to the actual December 20 measurement (23.697 L). Do **not** issue the seed more than once or on AWG1. New samples then increase totals separately on stable fill/drain events. Rates are shown as N/A until their first completed 5-minute/1-hour/24-hour observation period.
- `ota update` requires confirmed local-safe equipment state when the Zafro is connected. No detected Zafro connection permits bench OTA; no separate bench flag. Verified OTA image handling and local factory protection remain. The old 0.8.7 AWG1 needs a USB flash to acquire this change.

USB and MQTT outputs share the primary command formatter. Some worker-originated asynchronous service messages still appear on USB; MQTT command replies report rejected/stale requests and output-queue losses via `mqtt status`. CI compilation and connected equipment validation are distinct from a GitHub commit.

---

## Current common rev2 command changes (0.8.4 / 80401 candidate)

Normal `stop` now inhibits the compressor, confirms LOW internal fan, runs LOW for 60 s, then requests native standby. `auto set stop_postrun_s SECONDS` (USB, safe manual state, 10–300 s, volatile) changes the trial interval. `STOP_POSTRUN` serial diagnostic shows progress. If LOW cannot be confirmed, the firmware reports incomplete post-run and requests standby while inhibited. Normal AUTO WAIT uses LOW until the existing off dwell and native permission qualify, then restores production speed before release. Defrost and fault behavior retained. Connected validation pending.

`start TOKEN`, `stop TOKEN`, `reboot TOKEN` and `reset TOKEN` use the existing MQTT token gate. Start requests native power/inhibition and local dwell; stop requests inhibition followed by native standby. Reboot/reset requires a confirmed safe manual state and idle storage; stop first. For physically isolated bench hardware only, local USB `bench reboot` is available. Missing native status is not proof of isolation for remote reboot. Verify new status, not dispatch messages. Legacy direct native and auto commands remain for experiments. `production`, `operating_s` (per boot confirmed relay seconds), `outlet_c` and `outlet_rh` replace obsolete intake/PWM reporting. No release or connected ZAFRO test yet.

---

# AWG direct MQTT control (0.7.6 / 70601)
AWG2 first; do not install on operating AWG1 until AWG2 passes. SUP1 remains reset authority. HMI1 and WP1 unchanged.

Use the existing EMQX TLS broker, port 8883. Create separate AWG1/AWG2 credentials, each allowed to subscribe only to its own cmd and publish only to its own status, event, diag, availability. Admin may publish commands and read status. No retained commands. Clean session. No secrets in Git or chat.

Local serial in confirmed standby (or explicitly isolated AWG2 bench):
- mqtt configure USER PASSWORD
- reboot via local EN/USB after save
- mqtt status (connection phase, attempts, MQTT state, TLS error)
- mqtt off (immediate disable for current boot, no actuator change)
- mqtt clear (standby, removes credentials; reset to apply)

Subscribe to suelo/rancho/awg2/# (or awg1). Publish status, diag, version, memory, zaf status, auto status, ota status to cmd. Read-only diagnostic aliases return the same compact controller snapshot, not a complete serial dump. Status is retained; check availability and fresh=1. Unknown equipment fields use -1. Use fresh ready=1 token for each state-changing command: zaf arm TOKEN, zaf power on TOKEN, zaf power off TOKEN, auto on TOKEN, auto off TOKEN, stop TOKEN, ota check TOKEN, ota update TOKEN. Exact lowercase, one space before token, no retain. Tokens expire in 120 seconds and are consumed once. QUEUED/DISPATCHED_VERIFY_STATUS are not native command acceptance or physical confirmation. Verify subsequent fresh status before proceeding. Stop is not an emergency stop.

Bench sequence: baseline diag/memory and heartbeat; connect MQTT, verify fresh status, wrong/replayed token rejection, prohibited command rejection, then qualified native arm/power/auto transitions under safe physical conditions. Verify reconnect and reboot restore MQTT but not AUTO; verify existing recovery inhibition and manual operation, SUP health, heap/loop timing, Sheets and OTA coexistence. Disable MQTT if resource/timing regression. Do not auto-start on reset. No OTA release before hardware qualification.

OTA: AWG has no periodic polling or automatic installation, including after reboot. `ota check TOKEN` requests one manifest check. `ota update TOKEN` requests one fresh check and, if newer, installation only with confirmed compressor-off manual state at request and again before entering existing maintenance. No cached-manifest requirement, no automatic retry, pending request expires after 60 seconds. MQTT briefly goes offline for HTTPS (including Sheets), then reconnects with a new token. SD alone does not pause MQTT. Status includes ota_state (0 not checked, 1 checking, 2 current, 3 newer, 4 older, 5 failed), ota_candidate, ota_http and ota_result. Local serial uses the same commands without token; `ota cancel` cancels pending request only. Dispatch is not installation success. Verify version after reboot and existing boot/recovery state. SUP1/HMI polling unchanged; shared GitHub CA changes apply on their next build.

### 0.8.5 / 80501 operational recovery candidate
`start`/`stop` log `PRODUCTION_REQUEST source=USB|SUP1|MQTT`. Temporary native loss or verified unexpected standby during an active production request enters `AUTO_RECOVER` (reported production `STANDBY`), not an immediate hard fault; SUP cannot repeatedly clear confirmed hard faults. Full off dwell before powering on from unexpected/uninhibited standby, then normal local inhibited WAIT and factory permission before release. `stop` cancels recovery; `AUTO_NATIVE` diagnostic shows verification kind, observed frame count, minimum 5 frames, 3000 ms minimum verification duration, and recovery attempt/reason. Both thresholds must be met on a new decoded status; a normal or different discrepancy resets qualification. Existing authenticated MQTT and LAN formats unchanged. Recovery is bounded and relies on fresh known native status; hard thermal and failed-inhibition protection retained. Connected validation pending.

### 0.8.6 / 80601
An explicit start or qualified standby recovery power-on adopts a healthy native running compressor without issuing an artificial inhibit/release cycle. Restore CONTINUOUS/HIGH. Native permission and lockout govern ordinary startup and defrost recovery, without an additional ESP32 dwell. Local min_off_s remains a fallback only after unexpected OFF/link loss if native lockout has not been observed; AUTO_NATIVE reports restart_precaution. Unknown-link recovery and interrupted defrost continue to require inhibition. No command format changes.
