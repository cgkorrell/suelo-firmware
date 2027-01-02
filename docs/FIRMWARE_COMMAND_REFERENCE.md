# SUELO — Firmware operator command reference

Updated December 29, 2026. Current source baseline on main: AWG 0.8.16 / 81601, SUP1 0.8.8 / 80801, HMI1 0.3.5 / 30501. Installed PMON 0.1.1 / 10101 is the field candidate; coordinated PMON 0.1.2 / 10201 and SUP1 0.8.9 / 80901 source candidate described in section 14, not yet published or installed. Source, compilation, actual installed version, field verification and publication are distinct; check device diagnostics.

USB serial: 115200 baud, newline for AWG/SUP/HMI; PMON 19200 baud and startup setup window. See section 14. AWG ≥0.8.9 and SUP1 ≥0.8.5 use plain-text MQTT commands; no per-command token or appended authentication code. Broker login/ACL, LAN pairing secrets and the Sheets receiver key remain distinct. Replace argument placeholders with actual values. Never expose credentials. A request accepted or queued is not proof of completion.

## Telemetry terminology and compatibility

See [TELEMETRY_DICTIONARY.csv](TELEMETRY_DICTIONARY.csv), reconciled from the Dashboard modernization draft against source at 34836fd. Canonical dotted keys remain proposed normalization names, not serial commands or renamed wire fields. The dictionary preserves all original field/key mappings and adds selected current SUP, AWG MQTT and HMI aliases; it is not an exhaustive diagnostic counter or binary LAN schema. Source verification does not establish physical sensor placement or live receiver deployment.

- AWG exhaust = SHT_OUTLET_C/RH (air.outlet.temperature/rh); SUP plenum = plenum_c/rh (air.plenum.temperature/rh), not a per-AWG intake measurement.
- AWG evap/hot settings refer to evaporator inlet and compressor outlet respectively. HX grams is calibrated mass, not cumulative water production. SUP earth60/earth120 distance units remain unverified.
- AWG legacy intake, earth tube and external PWM columns remain in the 35-column Sheets schema but current samples leave them blank. SUP1 80801 logs its own site data to device-specific `/SUELO_SUP1_J1_*.csv` journal segments and the `SUP1` Sheets tab after receiver v4 deployment. Existing `/SUP1.log` is retained as historical data, not replayed. PMON integration remains pending.
- SUP schedule limits MIN_C/MIN_RH refer to plenum temperature/RH; SOC1/SOC2 are percent; SOLAR1_W/SOLAR2_W are electrical watts. SIM/NONE provenance must accompany power values. No live SOC or energy efficiency is established.
- SUP schedule mode -1=off, 0/1/2=fixed count, 3=auto; selected/pending are bitmasks (1 AWG1, 2 AWG2), not counts.
- Native ZAF power is ON/OFF, not watts. Fan 0/1/2=LOW/MED/HIGH; unknown is -1 in status and blank in journal. Relay reported is not independent physical feedback. SUP contact feedback is a separate reset-relay measurement.
- AWG journal and v3 wire system codes: 0 MANUAL, 1 OTA_MAINTENANCE, 2 OTA_FAILED, 3 OTA_BOOT_VALIDATION, 4 AUTO_WAIT, 5 AUTO_STARTING, 6 AUTO_RUN, 7 AUTO_DEFROST, 8 AUTO_FAULT, 9 AUTO_STOPPING, 10 AUTO_RECOVER. Sheets receiver maps to labels. OTA codes 0 NOT_CHECKED, 1 CHECKING, 2 CURRENT, 3 UPDATE_AVAILABLE, 4 OLDER, 5 CHECK_FAILED. Time quality 0 UNSYNCED, 1 SYNCED, 2 HOLDOVER; unknown capture time remains blank. Receiver adds boot_id, sequence, received_utc and upload_delay_s. Receiver v4 has been deployed and SUP1 rows observed; verify current uploads individually.
- Project yield is L/kWh; original proposed water.efficiency key uses Wh/L (reciprocal, 1000 divided by Wh/L). Do not silently change its unit or compute either metric from unmatched mass and power.

## 1. System diagnostics and logging

| Command | Devices | Purpose / result |
|---|---|---|
| `help` | AWG, SUP, HMI | Show implemented command syntax. |
| `status` | AWG, SUP, HMI | Current operating state; AWG includes sensors, controller, SD, native equipment, network and OTA. SUP has a separate operational report; HMI uses its diagnostic report. |
| `diag` | AWG, SUP, HMI | Detailed diagnostic snapshot; use before and after an operating change. HMI reports display/network/peer state, not direct equipment control. |
| `version` | AWG, SUP, HMI | AWG/SUP report identity and build. HMI currently prints READ_ONLY; use diag for version. Current AWG reports CORE=0.10.12 in source; verify installed version. |
| `memory` | AWG, SUP, HMI | Memory/stack/flash diagnostics as implemented by each device. |
| `diag on`, `diag off` | AWG | Enable/disable periodic detailed diagnostics (current boot). |
| `log quiet`, `log normal`, `log debug` | AWG | Change service verbosity in RAM; not a storage enable switch. AWG 81501 removes the temporary certificate probe; normal HTTPS error and memory diagnostics remain. |
| `telemetry on`, `telemetry off` | AWG | Enable/disable periodic serial telemetry; saved in NVS except during OTA maintenance. Does not disable SD logging. |
| `telemetry interval SECONDS` | AWG | Serial telemetry period 2–3600 seconds; RAM only, default 10. |
| `serial stats` | AWG | Engineering serial receive/overflow/invalid-line and loop timing counters. |
| `serial probe 0123456789 ABC xyz` | AWG | Engineering serial integrity probe; exact string, expect SERIAL_PROBE PASS. Not routine operation. |

## 2. Water production (AWG1/AWG2)

### `start` — request autonomous production

Prerequisites: no blocking maintenance/fault/stop transition, recovery guard ready, fresh known native status, idle native command queue and HX job, required sensors fresh, compressor below hot limit, valid controller configuration; known fan if already powered. Repeated start while requested or recovering is accepted without restarting the sequence.

| Stage | Related manual command or setting | Actual behavior |
|---|---|---|
| Inspect | `zaf status`, `auto status`, `diag` | Qualify current equipment and sensor state. |
| Arm | `zaf arm` | Arm native commands if necessary. |
| Native power | `zaf power on` | If OFF, wait for native permission, no lockout and required inhibition; request ON and verify. If already ON, skip power request. |
| Adopt or inhibit | `zaf comp inhibit` | Adopt a healthy running compressor without an artificial stop. Otherwise establish confirmed inhibition/relay OFF before controlled activation. |
| Configure | `zaf mode continuous`, `zaf fan high` | Establish continuous mode and normal production airflow as required; steps can be skipped or interleaved by native acknowledgments. |
| Release | `zaf comp release`, `auto set min_off_s VALUE` | Release inhibition when eligible. Native permission/lockout governs normal starts; uncertain interruption fallback may require configured off dwell. |
| Operate | `auto status`, `diag` | AUTO_RUN when qualified; waiting/start/recovery states are not failures by themselves. |

These are equivalent internal functions, not serial strings executed in order. Controller owns actuators while AUTO is active. It manages frost detection, defrost, drainage, thermal protection and unexpected native OFF recovery. Production request is not restored automatically after ESP reboot. USB, authorized MQTT and SUP LAN start use the same request handler.

### `stop` — orderly shutdown

| Stage | Related command or setting | Actual behavior |
|---|---|---|
| Cancel production | `auto off` (related, not identical) | Cancel pending start/recovery and leave AUTO ownership safely. SUP stop does not acknowledge a local protective fault. |
| Inhibit | `zaf comp inhibit` | Confirm compressor inhibition and relay OFF before post-run. |
| Airflow | `zaf fan low` | Request LOW and verify airflow setting. |
| Post-run | `auto set stop_postrun_s VALUE` | Wait configured duration after confirmed LOW (default 60 s, volatile). If LOW cannot be confirmed, keep inhibition and request standby with warning. |
| Standby | `zaf power off` | Request native OFF, verify power and relay OFF. |
| Disarm | `zaf disarm` | Disarm native manual commands; heartbeat continues. |

Completion: STOP confirmed: native standby. Already OFF can complete without post-run. Unknown status or muted TX may prevent confirmation; cancellation is not proof of physical shutdown. Inspect equipment safely if shutdown unconfirmed. Wait for confirmed standby before calibration or flashing. A SUP scheduler may subsequently issue a new request when its selection changes; use SUP schedule off for independent experiments.

### Automatic recovery and manual AUTO commands

Unexpected native OFF or qualified link/mode/fan anomaly may enter AUTO_RECOVER while production remains requested. Verify fresh known status; establish inhibition if necessary; wait native protection or uncertain restart fallback; request native power ON and reestablish production. Inspect auto status and diag. Do not repeatedly issue start to accelerate recovery. A failed recovery can enter protective fault/mute; do not assume relay OFF from loss of communication.

| Command | Behavior / prerequisites |
|---|---|
| `auto status` | Controller state, fault, recovery, airflow and production information. |
| `auto on` | Take ownership of an already powered, armed appliance with fresh sensors/status, known fan, idle queue and recovery ready. Adopt healthy run or establish inhibition first. Unlike start, does not power on a standby appliance. |
| `auto off` | Leave AUTO via inhibit and LOW fan, or cancel activation; does not guarantee native power OFF. In FAULT, acknowledge only when safe inhibit/standby is confirmed. Prefer stop for normal shutdown. |
| `auto fan low`, `auto fan med`, `auto fan high` | Request temporary airflow override in eligible AUTO state with fresh status/sensors, armed and idle native queue. |
| `auto fan reset` | Remove override and return airflow selection to AUTO. |
| `auto drain` | Request a drainage cycle when controller eligibility permits; verify AUTO airflow state. |
| `auto drain on`, `auto drain off` | Enable/disable periodic drainage, volatile; not a global disable of defrost drainage. |
| `auto defrost` | Request defrost when eligible. Controller inhibits compressor, waits for thaw qualification, performs drainage and resumes when native protection permits; timeout can fault. Related settings below. |

## 3. AWG operating settings

`auto config` reports current base configuration; `auto limits` reports allowed ranges/defaults and current airflow settings. `auto set SETTING VALUE` changes RAM configuration. Requires MANUAL, fresh known status, compressor OFF or inhibited, idle native queue and no OTA maintenance/failure. `auto save` saves base configuration only under same conditions. Drainage and post-run settings are volatile even after save.

| Setting | Range | Default | Meaning |
|---|---|---|---|
| frost_c | -20..5 °C | 0 | Frost temperature threshold |
| frost_s | 10..600 s | 120 | Sustained frost qualification |
| thaw_c | 0..20 °C | 5 | Thaw threshold; at least 0.5 °C above frost |
| thaw_s | 10..600 s | 60 | Sustained thaw qualification |
| hot_c | 40..85 °C | 75 | Compressor outlet thermal protection |
| min_off_s | 190..900 s | 200 | Uncertain restart fallback, not duplicate normal native lockout |
| max_defrost_s | greater than min_off_s and thaw_s; <=7200 s | 1800 | Defrost timeout |
| drain_interval_s | 60..3600 s | 600 | Periodic drainage interval |
| drain_run_s | 5..30 s | 10 | Periodic drainage duration |
| drain_thaw_s | 5..120 s | 60 | Post-thaw drainage duration |
| drain_min_c | -20..20 °C or off | off | Periodic drainage temperature gate |
| stop_postrun_s | 10..300 s | 60 | LOW airflow after confirmed inhibit during stop |

Time values must be integers. Invalid combined base settings are rejected. Do not change protection limits merely to accelerate testing.

## 4. Sensors and water measurement

| Command | Devices | Description / conditions |
|---|---|---|
| `inventory` | AWG | Enumerate DS18B20 ROMs. |
| `sensors inventory` | SUP | Enumerate earth-tube sensors. |
| `sensors status` | SUP | Site sensor and operating report. |
| `bind ROLE ROM` | AWG | Assign sensor ROM to role; use inventory first. AUTO must not own sensor configuration. |
| `unbind ROLE` | AWG | Restore factory aliases for role. AUTO must not own sensor configuration. |
| `sensor offsets` | AWG | Display temperature correction values. |
| `sensor offset ROLE VALUE` | AWG | Set correction -5..+5 °C for EVAP_INLET, COMP_OUTLET or SHT_OUTLET_C. Requires MANUAL, recovery ready, known safe compressor state and idle native queue. |
| `sensor save` | AWG | Persist offsets under same safe conditions. |
| `hx status` | AWG | Calibration, zero, scale, job and health status. |
| `tare` (alias `hx tare`) | AWG | Acquire unloaded zero and save calibration zero; requires confirmed standby, no production transition/ownership/maintenance and idle HX. |
| `cal GRAMS` | AWG | Acquire scale using known positive mass in grams, after tare; same standby conditions. Wait for completion and inspect hx status. |
| `hx clear` | AWG | Erase saved calibration; standby and idle HX required. Not a routine zero adjustment. |
| `water status` | AWG | Report cumulative production and transfer accounting. |
| `water seed MILLILITERS` | AWG | Initialize historical collected and transferred water in manual standby; use only deliberately with known historical volume. |

Calibration sequence: stop → confirm standby via diag → empty weighing container → tare → wait for completion → hx status → add known mass → cal GRAMS → wait for saved result → diag with mass → remove mass and verify near zero. Never tare collected water unintentionally. Calibration is per-device and retained in NVS.

## 5. Network and time configuration

Current syntax differs by device. PMON configuration is in section 14; do not substitute proposed common commands until implemented.

| Command | Devices | Description / persistence |
|---|---|---|
| `wifi ssid VALUE`, `wifi password VALUE` | AWG, SUP, HMI | Stage Wi-Fi credentials. No real credentials in shared logs. |
| `wifi save` | AWG | Save staged Wi-Fi; confirmed standby and idle HX required; reset/reboot to apply. |
| `wifi clear` | AWG | Remove override, revert to build fallback after reset; same standby conditions. |
| `wifi status` | AWG | Connection/configuration diagnostics. |
| `wifi reconnect` | AWG | Request reconnection, not a credential save. |
| `time status`, `time sync` | AWG | Report time quality; request NTP sync when connected. |
| `mqtt configure USER PASSWORD` | AWG | Save credentials for configured broker; confirmed standby/recovery ready or explicit isolated bench, no AUTO/maintenance/HX activity. Reboot to apply. |
| `mqtt clear` | AWG | Clear saved MQTT credentials and disable current connection; same configuration conditions. |
| `mqtt status` | AWG | Broker connection and command service status. |
| `mqtt off` | AWG | Disable MQTT until reboot; equipment state unchanged. |
| `mqtt host VALUE`, `mqtt user VALUE`, `mqtt password VALUE` | SUP, HMI | Stage broker settings individually. |
| `config save` | SUP, HMI | Save staged network settings; reboot to apply. SUP requires no pulse/pending reboot and no OTA block. HMI saves Wi-Fi and broker separately, so check for partial save. |
| `config cancel` | SUP | Discard staged changes, restore current configuration. No pulse/pending reboot or OTA block. |
| `config clear` | SUP | Erase network configuration; reboot to apply. No pulse/pending reboot or OTA block. |
| `mqtt on`, `mqtt off` | HMI | Persistently enable/disable MQTT. Local LAN display remains separate. |

AWG workflow: stop → wifi ssid/password → wifi save → mqtt configure → reboot → diag. SUP workflow: stage Wi-Fi and MQTT fields → config save → reboot → diag. HMI workflow: stage fields → config save → reboot → diag. Verify actual IP, time and broker connection. Broker host and site addresses belong in deployment guide; no credentials here.

## 6. Local authenticated communications

The current AWG, SUP1 and HMI1 parsers still explicitly require IP plus a 64-character hexadecimal pairing secret for each configured link. These are persistent LAN peer configuration values, not per-command tokens. Reuse existing matching secrets; do not append them to start, stop or MQTT commands.

| Command | Devices | Description / conditions |
|---|---|---|
| `health peer IP LAN_SECRET` | AWG | Configure SUP peer for health and start/stop requests. |
| `lan peer IP LAN_SECRET` | AWG | Configure HMI peer for read-only telemetry. |
| `health status`, `lan status` | AWG | Peer configuration and communications status. |
| `health clear`, `lan clear` | AWG | Remove corresponding peer configuration. |
| `health awg1 IP LAN_SECRET`, `health awg2 IP LAN_SECRET` | SUP | Configure corresponding AWG peer. |
| `health clear awg1`, `health clear awg2` | SUP | Remove corresponding AWG peer. |
| `health status` | SUP | Peer freshness, state, boot identity and reboot verification. |
| `lan peer IP LAN_SECRET`, `lan clear`, `lan status` | SUP | Configure/remove/report HMI peer, not AWG scheduling peers. |
| `lan DEVICE IP LAN_SECRET`, `lan clear DEVICE` | HMI | Configure/remove SUP1, AWG1, AWG2 or reserved PMON peer. PMON 0.1.0 does not supply this LAN telemetry yet. HMI does not issue equipment commands. |

AWG peer writes require confirmed standby, recovery ready, disarmed native interface, no AUTO/maintenance/HX activity; queued writes must report SAVED. SUP health and HMI peer changes require no pulse, conflicting OTA or pending reboot. Match peer keys at both ends; verify actual IPs and freshness. LAN scheduling does not depend on WAN or MQTT.

## 7. Supervisor scheduling and earth-tube fan (SUP1)

| Command | Purpose |
|---|---|
| `schedule off` | Disable scheduling and clear pending plan; leaves AWGs unchanged. |
| `schedule 0` | Request zero AWGs (send stop requests). |
| `schedule 1` | Request one eligible AWG; retain selected eligible unit, otherwise choose lower operating hours when both eligible. |
| `schedule 2` | Request both eligible AWGs. |
| `schedule status` | Report desired count, selection, pending requests, power source and sensors. |
| `schedule limits MIN_C MIN_RH SOC1 SOC2 SOLAR1_W SOLAR2_W` | Set RAM-only automatic demand thresholds. Temperature -40..60 °C, RH 0..100%, SOC thresholds 0..100% ordered, solar thresholds 0..100000 W ordered. |
| `schedule sim SOC SOLAR_W LOAD_W` | USB/MQTT simulated power inputs for current boot. SOC 0..100%, solar/load 0..100000 W. Explicitly simulated, not live measurements. |
| `schedule sim off` | Clear simulation; power readings unavailable in current implementation. |
| `fan duty VALUE` | Earth-tube fan PWM: 0 or integer 50..100 percent. Manual command; no pressure feedback control. |
| `fan status` | Site report including duty. |

### `schedule auto` — automatic demand

Prerequisite: schedule limits configured. Current SUP1 requires simulated power inputs and fresh plenum temperature/RH for valid automatic demand; PMON live integration is not implemented. Do not use simulation as unattended field energy control.

1. Read plenum temperature/RH and power inputs (related: sensors status, schedule sim).
2. If data invalid or below minimum temperature/RH, SOC1 or SOLAR1, demand zero. If first thresholds met, demand one; if SOC2 and SOLAR2 also met, demand two. Both SOC and solar thresholds must be satisfied; load is reported but not used in demand calculation.
3. Determine eligible AWGs using fresh health and production state (health status).
4. Select eligible unit(s), retaining existing eligible selection when possible; use operating hours for new single-unit selection.
5. Send explicit changed-demand stop requests and start requests at least ten seconds apart. In 0.8.8, loss of availability alone does not queue a STOP; failover can temporarily run both if an unavailable unit is actually running. Each AWG owns local safety and timing.
6. Inspect schedule status and individual AWG diag; request sent does not guarantee compressor ON.

Schedule settings and simulation are RAM-only. For independent AWG testing use schedule off; for actual stop requests use schedule 0 and verify each unit.

## 8. ESP restart and SUP reset maintenance

| Command | Devices | Description |
|---|---|---|
| `reboot` | AWG | Restart ESP only. Requires safe native equipment state and no production transition, AUTO ownership, OTA request/maintenance or HX job. Explicit reboot no longer depends on SD or volatile telemetry queue; unsaved RAM telemetry may be lost. Prefer stop first. |
| `reset` | AWG | Legacy alias of reboot, not a native appliance power cycle. |
| `reboot` | SUP | Restart SUP ESP with reset outputs inactive; no pulse/pending reboot or OTA block. |
| `reboot` | HMI | Restart display ESP; unavailable during OTA busy state. |
| `maintenance on`, `maintenance off` | SUP | Pause site scheduling/logging for current boot; no pulse or conflicting OTA. |

### `reset awg1` / `reset awg2` — hardwired ESP reset

Use `reset awg1` or `reset awg2` directly via SUP USB or authenticated MQTT. Prefer orderly AWG stop first when possible. This pulses EN, not a normal stop/start. Hardware readiness, resting contacts, no conflicting OTA/reboot or pulse, and 30-second cooldown apply. NC feedback faults recover automatically when contacts return to normal; reboot verification and counter storage do not gate resets.

Sequence: validate target and pulse blockers → persist in-flight reset → mark target health verification → energize selected reset output for 1000 ms → release and verify contacts → observe target boot/health. No automatic follow-on reset. Inspect health status and diag. The old fault status / policy / arm / remote / recovery command family is no longer implemented. A reset does not automatically restore AWG production. Do not repeat blindly if contacts or target boot are unconfirmed.

## 9. SD logging and synchronization

| Command | Devices | Description / persistence |
|---|---|---|
| `sd status` | AWG, SUP | Storage state and counters. AWG includes job timing/mounts/errors; SUP site log status. |
| `sd on`, `sd off` | AWG | Persist logging preference; idle SD worker required. Enable/disable journal storage and queue mount/unmount job. |
| `sd on`, `sd off` | SUP | Enable/disable SUP1 shared journal storage in RAM. Samples every 60 seconds; historical /SUP1.log is retained, not replayed. |
| `sd info`, `sd mount` | AWG | Queue capacity/mount probe. On-demand filesystem unmounts after job; mount is not permanent. |
| `sd unmount` | AWG | Queue unmount; does not disable future logging. |
| `sd files` | AWG | List up to 32 root entries. Not a file download command. |
| `sd test` | AWG | Write/read/verify temporary 64 KiB pattern, remove on success; preserve failed file. |
| `sd stress` | AWG | 100 independent test cycles; engineering diagnostic, not routine. |
| `sync status` | AWG, SUP | Journal writes/ACKs, fallback, errors, cursor and storage fault. |
| `sync now` | AWG, SUP | Request journal replay; configured cloud service required. |
| `sheets status` | AWG, SUP | Upload configuration/queue/ACK/failure status. |
| `sheets url VALUE`, `sheets key VALUE` | AWG, SUP | Stage receiver URL and the existing receiver authentication key. |
| `sheets save` | AWG, SUP | Save staged receiver config; Sheets off, no active sync/upload, valid URL/key and NVS; reboot to apply. AWG 81601 does not require connected ZAFRO or idle HX. |
| `sheets on`, `sheets off` | AWG, SUP | Enable/disable upload (AWG persistent). Off does not stop SD logging; in-flight upload may finish. |
| `sheets test` | AWG | Queue test sample when configuration or SD enablement and queue permit; verify status rather than assuming upload success. |

AWG journal sequence: acquire sample → validate identity/record → mount SD on demand → append and verify → unmount → replay batches when configured → advance acknowledged cursor after receiver ACK. Historical segments are retained. No routine format/delete command. Errors -301 device mismatch, -302 filesystem I/O, -303 corrupt journal, -304 full, -305 checkpoint, -306 conflict, -307 invalid telemetry (80701). Prior 80601 used -301 for invalid recovery state; 80701 fixes state 10. Receiver v4 deployed; verify actual ACKs. Do not format cards to fix validation errors.

## 10. Firmware updates (OTA)

| Command | Devices | Description |
|---|---|---|
| `ota status` | AWG, SUP, HMI | Current candidate, installer/boot validation/failure status as implemented. |
| `ota check` | AWG, SUP, HMI | Request manifest check without installation. Requires available network/poller and no conflicting update. AWG 81601 manifest checks do not change production eligibility. |
| `ota update` | AWG, SUP, HMI | Explicit request to check and install eligible firmware; see sequence below. |
| `ota cancel` | AWG | Cancel pending update request; in-flight check may finish without install. Not an abort of active flash write. |
| `ota acknowledge` | AWG, SUP, HMI | Acknowledge failure under device-specific safety conditions; not proof of successful update. AWG requires safe compressor state, no active maintenance/boot validation; compressor not released. SUP accepts authenticated MQTT or USB when OTA safety checks pass. |
| `ota event clear` | AWG | Explicitly discard retained OTA event, outside active maintenance/boot validation; not routine. |
| `ota on`, `ota off` | HMI | Change polling enablement for this boot. |
| `ota auto on`, `ota auto off` | HMI | Persist automatic OTA setting (legacy HMI behavior; prefer explicit updates). |

### Update sequence

AWG: stop → verify safe manual state (native known, relay OFF, native OFF or inhibited, idle queue) → ota update → check manifest → recheck eligibility (no AUTO/transition/HX/maintenance/failure/event-storage block) → quiesce storage/cloud → install to alternate application partition → reboot → validate native safe state and required SHT/DS/HX health → report boot pass or latch failure. Do not start production during maintenance. If failure, inspect diag/ota status and acknowledge only after safe state confirmed.

SUP: verify no reset pulse, healthy relay hardware/resting contacts and OTA storage, no unsaved config, startup guard and maintenance conditions as reported by ota status. Update verifies manifest/image, keeps reset outputs inactive, installs, reboots and validates. No reset authorization sequence or target reboot confirmation required.

HMI: request update when not busy, allow preparation/pause of MQTT, install/reboot/validate; no direct equipment actuation. Verify display, version via diag and peer freshness. Do not use automatic updates for field experiments without deliberate decision.

Compilation, bench validation, field validation and publication are separate statuses. Do not install an unverified candidate simply because it is newer.

## 11. HMI display configuration

| Command | Description |
|---|---|
| `brightness VALUE` | 10..100 percent; applies immediately and saves UI setting. |
| `sleep SECONDS` | 0..3600 seconds; zero disables sleep; applies and saves. |
| `language en`, `language es` | Select English/Spanish; save UI setting. |
| `rotation 1`, `rotation 3` | Select supported landscape orientation; check touch calibration afterward. |
| `rotation status` | Report rotation and touch calibration flag. |
| `touch cal` | Interactive touchscreen calibration; requires working display; saves orientation-specific calibration if NVS succeeds. |
| `touch status` | Report calibrated/not calibrated. |

HMI is read-only for equipment; no start/stop/reset controls. During OTA busy state configuration is rejected. HMI1 v0.3.5 System screen has four selectable panels (AWG1, AWG2, SUP1, HMI1) with the same live status/version/build/IP/uptime fields, each opening its own information screen. Remote IP comes only from HMI1's saved authenticated LAN peer address; “—” means unknown, not inferred from MQTT. HMI1 IP comes from its Wi-Fi interface. Four equal System controls are dim sun, brighter sun, ESP/ENG and FW Update, with FW Update opening the existing separate check/install submenu. Bottom Home/Water/Power/Events/System navigation uses icon-only touch tabs. The OTA verification and installation logic remains unchanged.

## 12. Native ZAFRO maintenance (AWG)

Prefer start/stop. Manual actuator commands require AUTO not owning actuators, fresh known native status, appropriate arm/idle state and recovery guard. Native ACK/status must confirm completion; queued command is not completion. Do not bypass local or factory protection.

| Command | Description |
|---|---|
| `zaf status`, `zaf stats` | Native status and communication/ACK counters; both print native status report. |
| `zaf arm` | Enable manual command transmission; fresh known status and idle queue required. |
| `zaf disarm` | Disable manual commands; heartbeat continues; does not switch equipment OFF. |
| `zaf raw on`, `zaf raw off` | Toggle raw frame logging; normally off. |
| `zaf power on`, `zaf power off`, `zaf power toggle` | Request native power state/toggle. ON/toggle require idle HX and recovery ready, no OTA failure latch. OFF is not orderly stop/post-run. |
| `zaf comp inhibit` | Request compressor inhibition; verify relay OFF and inhibit status. |
| `zaf comp release` | Remove inhibition when recovery guard and native conditions allow; does not override native lockout. |
| `zaf fan low`, `zaf fan med`, `zaf fan high`, `zaf fan cycle` | Request native fan speed or cycle; verify decoded fan. |
| `zaf mode dry`, `zaf mode basement`, `zaf mode living`, `zaf mode continuous`, `zaf mode cycle` | Request native mode or cycle; verify decoded mode. |

### Isolated bench provisioning only

`bench reboot`, `bench wifi save`, `bench lan peer IP LAN_SECRET`, `bench health peer IP LAN_SECRET`, `bench lan clear`, `bench health clear`: explicit exceptions for physically disconnected ZAFRO, SUP recovery disabled, no native status seen this boot, recovery WAIT_STATUS, disarmed/idle/unmuted native interface and no AUTO/OTA/HX activity. Do not use merely because communication failed on connected equipment.

## 13. Remote commands (MQTTX)

Publish to suelo/rancho/DEVICE/cmd (lowercase device), QoS 1, retain OFF. Read status, diag, availability and event topics as authorized. Never send credentials in command topics. Local LAN and USB remain independent.

AWG 0.8.9 and later: authenticated MQTT dispatches the same plain-text command line as USB, with existing equipment-state and OTA guards. Examples: `diag`, `start`, `stop`, `auto status`, `water status`, `ota check`, `ota update`, `reboot`. No rotating token, no suffix. Use local USB for credential provisioning and bench-only procedures; do not send secrets in command topics. A command reaching the dispatcher does not establish physical success.

SUP1 0.8.8: all USB commands are available through authenticated MQTT with identical plain-text syntax. Examples: `fan duty 50`, `schedule 1`, `schedule sim 65 500 150` (explicit simulation), `reset awg2`, `ota update`, `ota acknowledge`. Use `status`, `diag`, and `help`; never retain commands.

HMI accepts only diag, ota status, ota check, ota update on its own command topic. No equipment commands. PMON remote commands are listed in section 14.

## 14. PMON field integration

10401 temporary field SOC: one fresh valid BMS supplies estimated bank SOC; two usable packs supply capacity-weighted SOC. Raw ratios up to 110% are capped at 100%, larger invalid ratios and stale values remain missing. `diag`, `status`, `bms status` report source and cap status; raw BMS Ah/SOC remain visible in diag. Full-bank current/power only with two fresh packs. Existing HMI/SUP receive SOC without update; schedule remains OFF.

Source: [PMON.ino at compiled commit 00ecf430](https://github.com/cgkorrell/suelo-firmware/blob/00ecf430ca91232546f4271e800c5768cb38521e/apps/PMON/PMON.ino). This command set is from the separately compiled PMON integration candidate installed by USB at Rancho La Victoria on December 28–29. Main's PMON application remains a scaffold. Local Wi-Fi, MQTT, NVS, standard OTA partition migration, SW Victron and isolated battery 1 communications are verified on hardware with 10101; dual-battery addressing, SE installation, inverter calibration and actual OTA transfer remain unverified. No PMON OTA release has been published.

Field update Dec 30: PMON 10201 USB installation verified; both arrays and inverter online; BMS1 raw SOC 103.70% rejected, BMS2 offline; SD initialization -20, internal heap 3104 B, largest block 1268 B, MQTT later offline. PMON 10301 combines UART readers and defers OTA workers; `diag` reports internal heap, reader/cloud stack headroom, worker allocation and SD health. `ota status` is allocation-free; `ota check` allocates poll worker, `ota update` allocates installer only for a validated newer manifest. Allocated OTA workers remain until reboot. Qualify normal logging before any OTA request. SUP1 80901 installed by USB; PMON peer fresh, Sheets RAM fallback, persistent SD -20 and SHT recovery cycles. SUP1 81001 corrective source defers OTA stacks, retries failed SD initialization with MQTT TLS released, exposes full `sd status`, and finishes pending SHT measurements before MQTT calls. Keep scheduling off.

### USB startup configuration (19200 baud, Newline)

UART0 receives USB on GPIO3 for eight seconds after boot, then moves RX to GPIO27 for the southwest Victron; USB becomes diagnostic output only. Send `help` immediately after EN/reset. A completed nonempty command holds setup open until `run` or `reboot`. Credentials are not echoed. Use actual values without placeholder brackets.

| Command | Description |
|---|---|
| `help` | List setup commands and hold setup open. |
| `wifi ssid VALUE` | Stage Wi-Fi SSID. |
| `wifi password VALUE` | Stage Wi-Fi password. |
| `config save` | Persist staged Wi-Fi credentials to NVS; reboot to apply. |
| `wifi save` | Alias for `config save`; implemented even though not listed in setup help. |
| `wifi status` | Print shared Wi-Fi status. |
| `mqtt configure pmon PASSWORD` | Save dedicated PMON broker credentials; reboot to apply. Broker host is built in. Create pmon authentication and restricted ACL in EMQX first. |
| `reboot` | Restart ESP. |
| `run` | Exit setup and resume power monitoring without reboot. Does not apply credentials requiring reboot. |

### Authenticated MQTT commands (normal operation)

Use `suelo/rancho/pmon/cmd` with QoS 1, retain OFF, plain text. PMON must have WAN access to EMQX. Allow PMON to subscribe to its own cmd topic and publish its own status, diag, response, event and availability topics. Do not send broker passwords over MQTT. New 10201 peer/Sheets provisioning commands use the existing restricted MQTT connection and never echo secrets; experimental server verification remains disabled, so prefer private local provisioning when practical and never retain commands.

| Command | Description |
|---|---|
| `help` | List supported remote commands. |
| `status` | Short power/network report; absent or stale inputs are N/A. |
| `diag` | Installed 10101: same report as status on diag topic. Candidate 10201: detailed live Victron, both BMS peers, bank, inverter, memory and OTA partition diagnostics. |
| `version` | Device identity, firmware version and build. |
| `wifi status` | Wi-Fi connected flag and IP. |
| `ota status` | OTA readiness, poll state, candidate build, HTTP result, installer state, bytes and error. |
| `ota check` | Request authenticated manifest check; does not install. Requires ready OTA services, Wi-Fi and synchronized clock; rejected if another check is pending. |
| `ota update` | Check manifest and install only a newer validated PMON image; activates/reboots on successful verification. Same prerequisites; no update should be attempted until an approved image is published. |
| `reboot` | Restart when no OTA check or installation is active; SD queue retained. |

Installed 10101 also supports `bms status`, `bms scan`, `bms peer N` (2–15, volatile). Its legacy SD queue remains retained and uploads disabled. Single-battery SOC is not bank SOC, inverter watts provisional, total solar only when both MPPT readings fresh.

### Coordinated source candidate 10301/81001 (SUP1 corrective build)

| Device | Command | Result |
|---|---|---|
| PMON | `lan hmi 192.168.0.30 KEY` | Queue HMI peer configuration; verify saved IP and accepted requests with lan status. |
| PMON | `lan sup 192.168.0.10 KEY` | Queue independently keyed, read-only SUP peer configuration. |
| PMON | `lan status` | Both peers, bound/accepted/rejected status. |
| PMON | `bms peer N` | Candidate persists selected second address (2–15); does not write to batteries. |
| PMON | `sheets url URL`, `sheets key KEY`, `sheets save` | Stage existing receiver URL/key and persist while uploads off; reboot applies. |
| PMON | `sheets on`, `sheets off` | Persist upload enable; local SD journal continues. |
| PMON | `sheets status`, `sync status`, `sync now`, `sd status`, `mqtt status` | Acknowledgment, backlog, SD and network diagnostics. |
| SUP1 81001 | `pmon peer 192.168.0.20 KEY` | Save read-only PMON peer, matching PMON SUP key. |
| SUP1 81001 | `pmon status` | Authenticated feed freshness, accepted/rejected requests, completeness and provisional load. |
| HMI1 existing firmware | `lan PMON 192.168.0.20 KEY` | USB only. Use the PMON HMI key, distinct from SUP key. |

Keep schedule off for initial field qualification. SUP1 displays/logs LIVE power values but automatic scheduling still requires explicit bench simulation until actual measurements are qualified. Old PMON /queue.log and checkpoints are not migrated or deleted. Receiver v5 must be installed on existing spreadsheet-bound deployment and setup run before enabling PMON uploads; AWG/SUP records remain compatible. Missing array/bank values are blank rather than zero, complete solar only from two fresh arrays. PowerMonitor uses 33 columns (23 power values + record/provenance). No PMON actuator commands. Publication remains explicit and requires successful compilation and approval; first PMON OTA is not yet field-tested.

## 15. Reconciliation backlog (proposed, not implemented)

- Common diagnostics/version reporting (fix stale AWG core label and HMI version).
- Common Wi-Fi/MQTT staging, save and reboot workflow; retain actual per-device identity and existing authenticated access.
- Use reboot for ESP restart; reserve SUP reset for hardwired target pulse. Review redundant AWG reset and hx tare aliases.
- Clarify auto on/off versus start/stop; keep distinct maintenance behavior only if useful.
- Common on-demand OTA vocabulary; review legacy HMI automatic options.
- Common basic SD/status and named-peer configuration vocabulary where supported; do not add hardware capabilities just for symmetry.
- Topic-organized help and matching reference updates in same firmware commit.
- PMON 10301 / SUP1 80901 candidate implements read-only LAN and Sheets ingestion; PMON 10201 was locally compiled and USB-installed but failed SD mount with low internal heap. 10301 source correction saves 24 KiB normal-operation task stacks; local compile and field verification pending. Receiver v5 installed, headers and existing SUP1 uploads verified. OTA publication, physical measurement qualification and automatic energy scheduling remain pending.

Source references: libraries/SueloCore/src/controllers/BenchAWG.h, AutoAWGPolicy.h, TemperatureOffsets.h; libraries/SueloCore/src/services/AwgMqttPolicy.h, TelemetryJournal.cpp, SdService.cpp; apps/SUP1/SUP1.ino, SupSite.h, SupSchedule.h; apps/HMI1/HMI1.ino; apps/PMON/PMON.ino. This is a source-reviewed operator reference, not a new hardware qualification. Verify device-specific OTA/relay failure details against current diagnostics before unusual maintenance.


### SUP1 0.8.12 / 81201 — local Shelly equipment control

Site IPs: AWG1 .41, AWG2 .42, earth fan .43 on 192.168.0.0/24. Read-only polling every 10 s, stale after 30 s. `fan auto`, `fan on`, `fan off` persist mode; initial OFF. AUTO follows STARTING/ON/STOPPING, including defrost and recovery; unknown retains last demand (at boot adopts confirmed fan relay if AWGs unknown). `fan status` / `shelly status` report confirmed relay, W, Wh, V, A and freshness. `fan duty` still controls GPIO PWM only. `shelly awg1 on/off`, `shelly awg2 on/off` are explicit maintenance requests; normally stop AWG and allow post-run before cutting AC. No automatic AWG AC switching. Check actual relay confirmation in status; queued is not confirmed. MQTT commands use the existing authenticated dispatcher, never retain.

Install receiver v6 from cloud/Code.gs on the existing deployment and run setup before `shelly logging on` (persistent, default OFF). Existing SUP1 rows remain unchanged. Equipment tab gets one tagged record per minute via existing SD journal and authenticated uploader. Reserved SUP1 systemState=10 identifies equipment rows: value slots 0–4 AWG1 W/Wh/relay/V/A; 5–9 AWG2; 10–14 fan; 15 fan mode (0 OFF,1 ON,2 AUTO); 16 total W; remainder missing. CSV header remains legacy SUP1; interpret tagged rows using this map. Mixed batches use v4; old receivers reject rather than misinterpret them. Do not enable until v6 deployment confirmed. Stale readings blank, cumulative Wh not reset; use differences and exclude resets. HMI protocol unchanged. Firmware source candidate; compile/field status and release separate.
