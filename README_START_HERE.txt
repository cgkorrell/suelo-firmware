AWG2 — build 50005 commissioning source snapshot
Baseline: uploaded suelo-firmware(2).zip plus build 50005 overlay.
This is a standalone source snapshot, NOT a repository overlay or compiled binary.
Existing main repository already contains this AWG2 target if 50005 was committed.
No changes to shared control code or pin assignments; no credentials included.

Preferred: GitHub Actions > Compile firmware > successful build 50005 run > bench-AWG2.
Publish approved OTA release > select AWG2 and successful run ID. Do not select AWG1.
For initial USB flash use AWG2 sketch/target, not AWG1. Preserve NVS; do not erase flash.
If existing partition layout differs, use a full USB upload with correct partition scheme.
Arduino CLI alternative from extracted snapshot root (requires installed ESP32 core 3.3.0,
OneWire 2.3.8 and HX711 Arduino Library 0.7.5):
arduino-cli compile --fqbn esp32:esp32:esp32:FlashSize=4M,PartitionScheme=min_spiffs,DebugLevel=none --libraries libraries --output-dir build/AWG2 apps/AWG2
arduino-cli upload -p COMX --fqbn esp32:esp32:esp32:FlashSize=4M,PartitionScheme=min_spiffs,DebugLevel=none --input-dir build/AWG2 apps/AWG2
Replace COMX with verified AWG2 port; isolate compressor power during commissioning.

Serial 115200, newline. Confirm DEVICE=AWG2 BUILD=50005, standby, relay OFF.
Use existing credentials if present; otherwise provision locally in confirmed standby:
wifi ssid YOUR_SSID
wifi password YOUR_PASSWORD
wifi save
Reset via EN. Verify wifi status and time status.
sheets off
sheets url YOUR_EXISTING_APPS_SCRIPT_EXEC_URL
sheets key YOUR_EXISTING_SHARED_KEY
sheets save
Reset via EN. sheets on; sheets test; sheets status.
Verify AWG2 tab, not AWG1. Existing receiver supports both devices.
ota auto off; ota check; ota status. Verify AWG2/manifest.txt and current build.
Check inventory, sensor roles, hx status, independent tare/calibration, auto limits.
Do not copy AWG1 NVS or calibration. Verify physical probe placement and safe startup.
AWG2 has no SD or external PWM pin configured; RAM telemetry only, no durable offline journal.
No SD or PWM pins should be enabled until actual wiring is verified.

SUP1 integration: latest retrieved design uses authenticated local UDP challenge/response,
AWG port 42100, SUP1 port 42101, HMAC-SHA256, boot ID, uptime, health state.
Exact wire format, key provisioning and responder source not available in this snapshot.
Do not implement a competing protocol. Obtain current SUP1 source and responder before integration.
Keep AWG autonomous; no missing-heartbeat-only reset, no remote actuator commands in first phase.

Validation: existing cloud receiver tests v1/v2/v3 passed in reconstructed source tree.
No ESP32 compiler or physical hardware test performed here. Source snapshot is not a new release.
