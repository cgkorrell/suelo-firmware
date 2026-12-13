# AWG direct MQTT control (0.7.5 / 70501)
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

OTA: polling is off by default on AWG unless persistent auto-install is enabled. `ota on` enables 15-minute checks; `ota check TOKEN` requests one check. MQTT briefly goes offline for HTTPS (including Sheets), then reconnects with a new token. SD alone does not pause MQTT. Status includes ota_state (0 not checked, 1 checking, 2 current, 3 newer, 4 older, 5 failed), ota_candidate and ota_http. `ota update TOKEN` requires a fresh newer manifest and the existing native standby/maintenance guards; dispatch is not installation success. Never retain commands. SUP1/HMI polling unchanged; shared GitHub CA changes apply on their next build.
