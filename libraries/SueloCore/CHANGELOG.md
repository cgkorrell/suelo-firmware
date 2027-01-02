## 0.10.21 — 2027-01-01
- Permit explicit AWG pump provisioning through the existing authenticated MQTT command path as well as USB, without echoing keys. Keep disabled/confirmed-OFF requirements for reconfiguration; do not retain credential commands. Existing MQTT transport and plug-side countdown unchanged. Candidate pending compilation and field verification.

## 0.10.20 — 2027-01-01
- AWG local Tuya 3.3 pump control adapted from Marin; per-device USB provisioning, verified relay and local countdown, configurable weight thresholds and boot OFF verification. Hold existing water accounting during a pump cycle, save baseline before start and reconcile settled weight afterward. No SUP1 or cloud schema changes. Candidate pending compile and supervised field verification.

## 0.10.19 — 2027-01-01
- Share EP48100 read-only driver with BMON; optional single-address channel and bounded discovery. Existing PMON dual-address behavior unchanged.
- Add BMON MQTT identity and optional broker CA; other applications retain their existing configuration.

## 0.10.18 — PMON experimental reliability simplification
- PMON batches five one-minute samples into one SD mount, removes per-row readback, keeps one cached acknowledgement cursor and writes checkpoint A (legacy B retained for replay). Existing AWG/SUP journal behavior unchanged. Add caller-owned single-shot OTA download; PMON uses one transient worker for manifest and installation, with existing verified image path. No schema changes. Candidate, not field qualified.

## 0.10.17 — explicit AWG fault reboot
- Permit operator reboot in a latched fault, including TX muted, when fresh native status confirms compressor OFF and standby/inhibition with no command in flight. Remove weighing and pending manifest checks as normal reboot vetoes; retain production transition, active OTA/boot validation and native equipment checks. Supersedes unpublished AWG 81701 candidate from Core 0.10.16. No other device release requested.

## 0.10.16 — non-latching extended AWG defrost
- Continue passive defrost past the advisory max_defrost_s threshold with confirmed compressor inhibition; retain existing thaw qualification, drainage, native restart permission, stop handling and genuine equipment faults. Report extended defrost in existing auto status. AWG source candidate; compile and field verification pending.

## 0.10.15 — SUP1 field SD and sensor correction
- SUP1 only: defer OTA stacks until explicitly requested; retry SD initialization once after releasing MQTT TLS if ordinary mount fails, retain that policy until reboot only after successful recovery; expose full SD diagnostics. Other callers retain existing SD policy. Finish SHT measurement before potentially blocking MQTT calls; validity rules unchanged. No wiring, schema, receiver, relay or scheduler change. Source candidate pending compile and field verification.

## 0.10.14 — PMON local telemetry and shared journal
- Extend existing read-only LAN responder for PMON with independently keyed HMI/SUP peers, full versus partial solar validity and provisional inverter power. PMON journal uses the existing 23-value v3 envelope and a separate CSV header; AWG/SUP schemas unchanged. Source candidate only.

## 0.10.13 — PMON initial network integration
- Permit PMON as a device target of existing MQTT and authenticated on-demand OTA services. Existing AWG identities and behavior unchanged; PMON source candidate only, no field or publication approval.

## 0.10.12 — SUP1 shared telemetry journal and cloud upload
- SUP1 reuses the existing SD/Sheets workers and v3 envelope with separate local CSV and spreadsheet headers; preserve all AWG journal files, wire schemas, IDs, retries and acknowledgments. Shared Sheets service accepts the existing SUP Wi-Fi/SNTP callbacks, without starting another connectivity worker. Add SD status accessors for SUP1. Receiver v4 adds SUP1 support while retaining AWG v1/v2/v3. SUP1 MQTT skips server certificate verification per user decision; broker login and authenticated OTA remain. Site scheduling no longer creates a STOP solely on lost availability; explicit reduced demand and one-time requests remain. Source candidate; integration/field validation pending.

## 0.10.11 — independent Sheets configuration and OTA manifest checks
- AWG `sheets save` no longer requires native standby or idle HX711; existing service validation, uploads-off requirement, NVS save and reboot-to-apply behavior remain. Manifest checks no longer change production eligibility; actual installation/boot/failure maintenance and native control remain unchanged. Source candidate; bench and field validation pending.

## 0.10.10 — simplified experimental cloud connectivity
- Google Sheets HTTPS and AWG MQTT TLS use `setInsecure()` intentionally; retain encryption, existing Sheets key and broker username/password, but no server certificate authentication. Remove temporary Sheets TLS probe and AWG-specific CA dependencies. MQTT no longer waits for NTP; telemetry time handling is unchanged. Keep shared TLS/SD memory coordination, authenticated GitHub OTA, native equipment control and journal ACK/replay unchanged. User accepts interception risk; source candidate, not bench or field qualified.

## 0.10.9 — temporary Google Sheets TLS diagnostics
- On a Google Sheets POST certificate verification failure with `log debug` enabled, run one credential-free, certificate- and hostname-validated ESP-TLS probe per boot after releasing the original client. Report CA parsing, runtime clock/library versions, verification flags and peer details where available. Use the existing HTTPS worker and lease; retain the original upload result, trust anchors, journal acknowledgments and normal equipment control. Diagnostic candidate only; remove the probe once the cause is resolved.

## 0.10.8 — explicit production transition status
- STARTING reports an accepted production request awaiting startup or native restart permission; STOPPING reports accepted inhibit, LOW post-run, and native standby. Reuse the authenticated heartbeat and HMI state field. HMI continues labeling active production RUNNING. No actuator, compressor-protection, or command wire changes.

## 0.10.7 — journal recovery state compatibility
- Accept AUTO_RECOVER (10) in journal encode/decode; distinguish invalid telemetry (-307) from device mismatch (-301). No SD or native control changes.

## 0.10.6 — accept healthy native startup without cycling
- Following explicit production start or our own power-on after qualified standby dwell, accept an already-running native compressor when required sensors, native permission/lockout, mode/fan and inhibition state are healthy. Configure CONTINUOUS/HIGH without deliberately inhibiting/releasing. If the native mode change itself stops the compressor, use existing inhibited WAIT. Use native permission and lockout for normal standby power-on, compressor release and post-thaw drainage; no duplicate local 200 s qualification. Retain configurable off-time fallback only after unexpected OFF or lost native status when native lockout has not been observed; observing OFF relay with lockout active and permission withheld removes the duplicate wait. A fallback satisfied before native power-on is not repeated. Unknown-link recovery inhibition, thaw/drain, confirmed protection and normal stop post-run retained. No automatic production request on ESP boot. No protocol timing changes.

## 0.10.5 — autonomous native recovery
- Unexpected native OFF/unknown-power and otherwise non-safety mode/fan anomalies require at least five distinct observed decoded frames spanning at least 3 s, with normal or different status resetting qualification. Confirmed native OFF or stale native status during AUTO enters local AUTO_RECOVER rather than permanent immediate fault. Existing six-second status freshness, inhibit/mute fallback, thermal protection, and native ACK checks retained.
- AUTO_RECOVER is reported as STANDBY while local production remains requested. Fresh known status is required before rearming; if still ON and not inhibited, the first native goal is inhibition. Confirm uninterrupted native standby for the full configured off dwell and native permission before power ON; reapply the normal inhibited WAIT before release. Also defer an explicit start from uninhibited standby. Bound recovery to three attempts per production request, replenished after 15 min stable RUN, and min-off + 300 s per recovery episode. No blind toggle/release or automatic recovery from confirmed HOT/inhibit/command faults. Explicit STOP cancels recovery; SUP STOP cannot clear a hard fault. USB/SUP1/MQTT source logged on every production request. An interrupted defrost resumes full thaw/drain qualification after recovery. STOP while a recovery power-on is outstanding waits for its result and does not trip merely because standby persists. No waveform changes.

## 0.10.4 — normal shutdown LOW airflow
- Start the default 60 s post-run only after native inhibit, relay OFF and LOW fan confirmed; then native standby. If fan goal fails, explicitly report incomplete post-run and request standby with inhibition retained. Existing stop timeout includes the post-run interval. `auto set stop_postrun_s 10..300` is volatile.
- Keep LOW during ordinary AUTO WAIT and auto-off inhibition; restore production fan and mode before release, with existing 200 s dwell and native permission/lockout. LOW fan-only goal is allowed while inhibited during native lockout; connected hardware behavior needs verification. Defrost and fault protection unchanged.

## 0.10.3 — slow HX711 acquisition
- Read at most once per second, without changing hardware RATE. Remove early-ready timing rejection; retain invalid-word, missing busy transition, repeated code and ready timeout checks, automatic recovery and NVS calibration. Eight accepted samples for tare/calibration, normally about eight seconds. Remove obsolete fast diagnostic counter.

## 0.10.2 — bind production request to heartbeat uptime
- Include existing signed response uptime in the SUP production command; accept once per uptime second, including duplicate query/reconnect cases. Older monitor-only health remains compatible. SUP1 80301 required for production requests to AWG 80201. Report pending production transitions and allow ordinary native stop despite an OTA failure latch.

## 0.10.1 — explicit AWG production requests
- Common start/stop from USB, authenticated MQTT and SUP challenge response. Native power, inhibit, off dwell and standby remain acknowledged local operations. Coarse production and confirmed relay seconds per boot added to existing heartbeat. Safe manual reboot/reset and explicit isolated USB bench reboot.
- Remove inactive AWG external PWM, earth and intake command paths; preserve NVS and Sheets schema placeholders. Inventory distinguishes pending conversions. No SUP/HMI behavior change required for existing links.

## 0.10.0 — common AWG rev2 commissioning
- Remove intake demand and temperature-driven fan choice from autonomous policy. Retain local evaporator/hot sensor qualification, native compressor dwell, recovery, defrost and drain; normal internal fan HIGH with existing override.
- One exhaust SHT on fixed rev2 I2C pins, probe 0x44/0x45; preserve missing legacy telemetry fields and NVS layout. Common identity provisioned via USB before driver initialization.

## 0.9.9 — SUP1 earth sensor fault isolation
- Keep broadcast conversion for a clean powered bus and existing JTMP AWG behavior. On JFAN only, a mixed/unclean scan now permits individual nonblocking conversion of externally powered probes; unsupported-power probes remain invalid. Preserve CRC, range, role uniqueness and conversion-complete checks.

## 0.9.8 — SUP1(r2) integration candidate
- SUP1 uses explicit one-shot OTA requests, sharing the existing TLS memory lease with MQTT. HMI polling unchanged.
- Expose SDCardDriver end() to release card resources after SUP1 logging. No new storage service.

## 0.9.7 — AWG consolidation development
- Retire the temporary 60-minute native fan stress test and its associated test-only exclusion conditions; preserve manual native fan commands, compressor controls, recovery and maintenance guards.
- Development change only; no new AWG release or hardware qualification implied.

## 0.9.6 — AWG command-driven OTA
- Remove AWG periodic polling, persistent auto-install opt-in and scheduling. SUP1/HMI1 polling remains unchanged.
- One explicit `ota update` request fetches a fresh manifest and, if newer, enters existing maintenance only after confirmed compressor-off manual state at request and install time. No automatic retry or delayed install; pending request expires in 60 seconds. `ota check` is read-only with respect to equipment; `ota cancel` cancels a pending local request, not an active flash.
- Report OTA result in existing status. Keep 0.9.5 shared TLS memory and GitHub CA corrections.

## 0.9.5 — AWG on-demand OTA and shared TLS memory
- AWG polling off by default, explicit auto opt-in preserved, optional polling every 15 minutes. Token-gated MQTT OTA check/update reuse the local dispatcher and native installation guards.
- HTTPS requests briefly pause AWG MQTT and release TLS memory before starting; MQTT reconnects after the existing shared lease is released. SD does not require MQTT disconnection.
- Replace broad GitHub trust store with Let's Encrypt X1/X2/YR/YE roots. Keep TLS verification and firmware hash/image validation.

## 0.9.4 — AWG MQTT integration candidate
- Restore the direct SUP1/standalone-probe MQTT connection sequence; remove explicit TLS preconnect and short-write tracing.
- Run the existing MQTT worker on core 1 at priority 1 (Arduino loop scheduling context), retaining the receive-poll yield, HTTPS handshake lease and control-loop command dispatch. No changes to credentials, CA, command policy or OTA.

## 0.9.3 — AWG MQTT watchdog fix
- Yield one FreeRTOS tick when the TLS receive buffer is empty, preventing PubSubClient 2.8 CONNECT busy polling from starving the core-0 idle task. Keep the task watchdog enabled.
- Log short TLS writes without logging credentials or packet contents. No changes to broker, trust anchors, native control, or OTA.

## 0.9.2 — AWG MQTT staged connection
- Establish and report the verified TLS connection separately from MQTT CONNECT/CONNACK, with timings and heap at TLS success.
- Match SUP1's five-second MQTT socket timeout. Preserve existing CA, broker, credentials, command guards and OTA behavior.

## 0.9.1 — AWG MQTT connection diagnostics
- Reapply broker CA and handshake timeout after stopping TLS before each MQTT connection attempt, matching SUP1.
- Report connection phase, attempt count, MQTT state and TLS error without exposing credentials. No change to command authorization or native control policy.

## 0.9.0 — direct AWG MQTT control candidate
- Optional per-device TLS MQTT worker; local-only credential provisioning, clean sessions, expiring one-use command tokens and a narrow command allowlist.
- Dispatch only on the existing AWG control loop; preserve native actuator, recovery, AUTO and OTA guards. Remote status distinguishes stale/unknown equipment and dispatch from confirmed state.
- AWG2 first hardware qualification; no automatic restart or SUP1/HMI1 changes. WP1 remains separate.

## 0.8.0 — multi-device monitoring candidate
- Extend read-only LAN telemetry with independently valid AWG measurements and SUP1 supervision snapshots.
- Enable AWG1 LAN monitoring; retain all existing standby, actuator and restart guards. SUP1 serves HMI only.
- No daily water estimate fabricated. Hardware and timing qualification pending.

## 0.7.2
- Explicit isolated AWG2 bench provisioning for Wi-Fi and authenticated LAN peers; normal standby gates unchanged. HMI reports UNKNOWN when native equipment status is unknown.

# SueloCore changelog

## 0.7.1 — serial qualification candidate

- Bounded serial parser, whitespace normalization, invalid-byte rejection and credential-safe counters.
- Quiet fresh-install default; volatile reporting interval; existing preferences preserved.
- Root cause of build 60001 rejection not yet established; hardware qualification required.

## 0.7.0 — AWG2 LAN integration candidate

- Add explicit application identity for AWG OTA polling, installation, diagnostics and new cloud samples; retain legacy overloads and existing AWG1 identity.
- Add optional AWG2-only read-only authenticated LAN responders for SUP1 and HMI1; isolated low-priority worker, no control or automatic restart request path.
- Preserve control policy, AWG1 hardware profile, sensor/SD data format and existing NVS configuration. AWG2 SD profile follows prior wiring plan, with default mounting off if no preference is saved; tipping input remains disabled.
- Report fresh calibrated HX711 mass in grams as an optional LAN field; no inferred daily production.
- Real target, timing and OTA qualification pending.

## 0.6.0 — proposed baseline, December 2026

Baseline incorporates the shared OTA compatibility restoration merged in HMI1 PR #1. The earlier AWG2 commissioning revision inadvertently reverted the SUP1 OTA interfaces.

- Both legacy AWG and independent-device `OtaPollService::begin` interfaces are retained.
- `completedChecks`, `candidateBuild` and independent-build `OtaInstaller::start` are available again.
- HMI1 is a supported independent OTA target.
- All five application compilation checks passed on the HMI1 PR. Runtime tests of rebuilt AWG/PMON/SUP1 images are not implied.
- This version-management package changes library metadata, documentation and build/release tooling only. It does not alter runtime C++ or deployed firmware.

The library version applies to the source baseline after this package passes CI and is merged/tagged. Historical binaries are not retroactively relabeled. Earlier library metadata said 0.5.0 across multiple different source revisions; use exact commit and binary hashes to distinguish them.
