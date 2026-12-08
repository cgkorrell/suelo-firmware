# SUELO 0.3.0-rc4c (build 30410)

AWG1/AWG2, Arduino-ESP32 3.3.0, Minimal SPIFFS 4 MB / two 1,966,080-byte application slots. Overlay directly onto rc4b-fix3 (including 30409 test version). No SD or USB application upload is required if 30409 is operational. PowerMonitor OTA is not included.

## 1. Migrate the cloud receiver FIRST

In the SUELO telemetry spreadsheet, Extensions > Apps Script. Replace Code.gs with cloud/Code.gs from this package and save. Run `setup` once in the editor, authorize if prompted. It preserves the original 26 columns and existing rows, adds four columns to AWG1/AWG2 (AA:AD: firmware_version, firmware_build, system_state, ota_state), and initializes the Events tab if empty. Existing unexpected headers cause an error instead of overwriting data. The existing SUELO_KEY script property is unchanged. Do not share the key.

Deploy > Manage deployments > edit the existing web app > select New version > Deploy. Keep execute-as-Me and existing access setting, use the same existing deployment URL. Verify current 30409 telemetry still uploads (`sheets status`, `sheets on` if disabled, `sheets test`). Do not publish 30410 before the receiver is updated. Legacy v1 telemetry continues to work with new receiver. New rc4c telemetry uses v2.

## 2. Publish build 30410

Extract package into C:\Development\suelo-firmware, replacing changed files. Commit and push. Check all three CI builds and tests. Download bench-AWG1 from that exact successful run; extract ota-publish and add AWG1_0.3.0-rc4c.bin to C:\Development\suelo-awg-ota\AWG1, retaining all old binaries. Replace manifest.txt only. Commit and push. No Arduino IDE upload. Optional automated publication workflow is described below.

On AWG1 (30409, isolated compressor for bench qualification), enter commands individually: `telemetry off`, `sheets on` if needed, `ota check`, `ota status`. Require UPDATE_AVAILABLE / target 30410. If CURRENT or OLDER, verify the raw manifest and allow cache propagation; do not force a downgrade. `ota update`. Expect successful image verification and automatic reboot into app0. No physical compressor-start command should be issued. Fan settings are not intentionally changed by installer; PWM output is briefly interrupted at reset. This remains standby qualification, not validation of active compressor operation.

## 3. Validate the rc4c boot

After reboot, serial `version`, `ota status`, `memory`, `sheets status`, `wifi status`, `zaf stats`, `serial stats`. Expected build 30410, current app0 / next app1, `auto_install=0`, journal_phase=2, no storage fault, `OTA_EVENT OTA_BOOT_PASS`. Boot diagnostics require fresh inlet/outlet SHT31 readings, three JTMP roles, valid HX raw acquisition and fresh known ZAFRO status showing standby or inhibited compressor with relay reported off. JFAN/SD, HX calibration and internet availability are not required for this check. Validation has a 30-second timeout and does not automatically release the compressor. No automatic rollback claim: this is application-level validation, not ESP-IDF rollback enablement.

If Sheets was enabled before OTA it is restored by the journal. Otherwise `sheets on`. Once connected and NTP synchronized, a terminal boot event should upload to Events, and `event_pending=0` after matching acknowledgement and clearing NVS. A manual installation from 30409 has no rc4c start event, so its source build and start UTC are unknown in the new event record. Its terminal record is generated after health validation. `received_utc` is the server receipt time, not the device event time. Timestamp fields may be blank if NTP wasn't ready. Check AWG1 AA:AD for new records. Legacy rows retain blank metadata.

## 4. Test automatic installation

Only after 30410 works and `event_pending=0`, enter `ota auto on`. The preference is stored in NVS; `ota status` must show `auto_install=1`. Keep `sheets on` and `ota on`. Modify only libraries/SueloCore/src/config/OTAConfig.h to VERSION="0.3.0-rc4c-test" and BUILD=30411. Commit/push, confirm all CI builds, publish new artifact/manifest as above. No `ota update` command and no USB upload. Automatic polling is every 60 seconds; raw GitHub caching may delay detection. Automatic eligibility is checked every five seconds after a fresh manifest is available. The device must see a known ZAFRO state, no pending control/HX job, no maintenance/failure/boot latch and no unacknowledged event (if cloud is configured). Active ZAFRO must already be inhibited or armed so an inhibit command can be issued; starting with compressor running is NOT part of this first test.

Expected boot into app1, version 30411, auto_install=1, journal_phase=2, current manifest, two Events rows for this update (OTA_MAINTENANCE_BEGIN and OTA_BOOT_PASS), new AWG1 telemetry rows with 30411. The two event rows are uploaded after the update, not live during flash writes. This is a bounded NVS outbox (one update lifecycle at a time), not an unlimited event log. If Sheets is configured, the next update waits for the previous event to be acknowledged; enable Sheets and check the receiver if pending persists. If Sheets is not configured, subsequent updates may replace the previous locally retained terminal event. `ota event clear` explicitly discards the pending event, but cannot retract an already-sent event. Use only if intentionally abandoning it. `ota auto off` is persistent; `ota off` stops periodic polling until re-enabled or rebooted, but an explicit check is possible.

If an update fails: inspect `ota status`, `memory`, `sheets status`; no automatic retry while failure latch is set. `ota acknowledge` is deliberate operator approval after investigation (safe/idle status required); it does not release compressor. If auto is enabled and failure is acknowledged, the same still-newer manifest may be retried. Turn `ota auto off` first when investigating. If firmware cannot boot at all, USB recovery may be needed. Prior app image may remain in inactive slot, but automatic rollback is unqualified.

## 5. Optional release publication workflow (no need to set up for the first rc4c update)

Use a fine-grained personal access token scoped to the cgkorrell/suelo-awg-ota repository with Contents read/write. Store it as an Actions repository secret named OTA_PUBLISH_TOKEN in suelo-firmware, never in code, ESP32 or manifest. Use GitHub Actions > Publish approved OTA release > Run workflow on main. Select AWG1 or AWG2 and enter the numerical run ID from the successful Compile firmware run URL. The workflow checks that the selected run is successful from the source repository's main branch and compile.yml, downloads its specific CI artifact, validates target, size, SHA-256, build monotonicity and immutable binary name, and commits the new binary/manifest together to the distribution main branch. Old binaries remain. No automatic deployment on source push; explicit workflow dispatch is approval. Token and workflow must be tested on actual GitHub. Manual publication is still supported.

## 6. Scope and known limitations

- Proven fix3 streaming implementation unchanged (header adds read-only error accessor).
- Shared HTTPS lease retained. Ordinary telemetry is suspended during OTA; unuploaded RAM measurements can be lost on reboot until SD buffering is implemented.
- Boot journal and automatic setting survive application updates through NVS. NVS failure blocks progress where detected. Event record is separate from the older journal; no guarantee across arbitrary NVS corruption.
- Telemetry system_state is MANUAL / OTA_FAILED / OTA_BOOT_VALIDATION / OTA_MAINTENANCE; samples are normally suspended during validation and maintenance, so the Events worksheet records maintenance intervals. OTA state in samples is manifest status, not download progress.
- Failure events currently use generic maintenance/interruption error -230 if no installer error is available, -231 for boot-health timeout, -232 for boot journal failure. Transfer error codes remain as in fix3.
- Persistent event timestamp can be blank before NTP; event receipt time is included by receiver. Firmware versions are present in telemetry; events identify source/target by integer builds.
- Auto installation is opt-in; failure latch is intentionally stricter than automatic retry/backoff. Event send retries every 30 seconds. The manifest poll interval remains 60 seconds for development; caching is not changed.
- No cryptographic signing added; HTTPS plus SHA-256 as agreed. Factory inhibition retention during communications interruption, active load OTA, fan continuity across reboot, corrupted newly booted firmware recovery and automatic rollback not yet qualified.
- Host tests cover manifest, pure automatic eligibility policy, actual Apps Script receiver with mocks, release publication script and existing ZAFRO protocol driver; no target compilation, real cloud migration, or hardware test performed in the build environment.
