# Engineering backlog — December 14, 2026

Current priorities for the revised architecture; supersedes the HMI1 build 10001 backlog. Historical qualifications and decisions remain in git history and existing device-specific documents.

| Priority | Work | Completion |
|---|---|---|
| P1 | AWG common application | One sketch and compiled binary; explicit persistent AWG1/AWG2 identity with existing NVS calibration, credentials, sensor bindings and OTA journal retained. Unconfigured identity must not default to AWG2 or activate hardware. |
| P1 | AWG local controller | Remove intake demand, intake-temperature fan algorithm, intake SHT, earth sensors/PWM and their commands; preserve native inhibit/release, local safety and defrost/drainage. Update OTA boot-health requirements for sensors actually installed. |
| P1 | AWG start/stop | Common USB/MQTT/LAN dispatcher. Reuse existing native sequencing (recovery, arm, power, inhibit, off dwell); explicitly report accepted/waiting/unavailable rather than falsely reporting dispatch as success. Preserve token-gated MQTT and authenticated LAN. |
| P1 | AWG build/OTA | Compile common AWG once, preserve device-specific manifest targets and immutable provenance; update existing build scripts/tests, not release infrastructure. |
| P1 | SUP1 (separate workstream) | SUP1(r2) assembled and individual circuits bench-tested; use final pin map in PinMaps.md. Integrate plenum/earth sensors, fan default OFF (OFF or 50–100%), SD logging, on-demand OTA and existing hardwired resets; simple change-driven zero/one/two scheduling, 10 s request stagger, coarse AWG state. Intermittent DS18B20 and actual NO-to-EN resets/channel mapping remain integration items; no further standalone qualification. |
| P1 | PMON (separate workstream) | Recover earlier working source, reconcile actual wiring and validate measured inputs before automatic energy scheduling. |
| P2 | HMI/dashboard | Adapt to SUP1 intake/earth telemetry and common AWG production state; no fabricated legacy values. |
| P2 | Integrated operating test | Confirm identities and retained settings, start/stop with local protections, defrost/drainage, measured water, logging and legitimate OTA update. Verify scheduling without WAN; do not repeat already demonstrated standalone MQTT checks. |
| P2 | Field experiments | Establish real energy thresholds and water/kWh; defer pressure feedback and optimization until hardware and measurements exist. |

## AWG source review / pending decisions

- Both old sketches call BenchAWG with different identity, PWM and SD default. Final AWG rev2 drawing supplied Dec 14 confirms DS18B20 GPIO25, SHT SDA17/SCL16, HX711 DT14/SCK13, SD CS22/MOSI23/MISO19/CLK18, ZAFRO ESP TX32/RX35 and EN reset. Exhaust SHT address not shown; verify 0x44/0x45 during initialization. Both boards assembled and individually tested; integrated common firmware still pending.
- Preserve old NVS keys (ds_, hx_, wifi_, sheet_, awglan_, awgmqtt_, ota_ plus awcfg1/tempofs1 structures); do not erase flash or silently reinterpret calibration. Remove obsolete config fields from active behavior while preserving old binary layout or explicitly migrate.
- AutoAWGPolicy currently gates release on RH, selects fan from intake temperature, and requires intake validity. BenchAWG also checks intake/earth in OTA boot validation, MQTT diagnostics, LAN and Sheets; remove all active dependencies. Preserve existing reset-health OK/BUSY meaning when exposing coarse scheduling state.
- Current auto-on assumes native equipment powered/armed and fresh sensors; simple start must coordinate these existing commands rather than merely alias auto on. Current MQTT completion denotes dispatch, not actual acceptance.
- Temporary fan-only stress-test runtime retired on the common-AWG branch; retain normal native fan control. No integrated candidate yet.

## SUP1(r2) integration candidate 80001
- New pin map, reused SHT31/DS18B20/PWM drivers, 60 s SD text log `/SUP1.log`, manual fan OFF or 50–100%, pressure unavailable. Existing registry maps the three detected ROMs to earth inlet/60/120; verify physical labels during integration.
- Site scheduling disabled at boot. `schedule 0/1/2` selects a fixed count; `schedule off` relinquishes control without changing AWGs. `schedule limits MIN_C MIN_RH SOC1 SOC2 SOLAR1_W SOLAR2_W`, `schedule sim SOC SOLAR_W LOAD_W` (USB only), `schedule auto`. Volatile bench settings, no assumed field thresholds. Auto uses gross solar and SOC; load is telemetry. No real PMON source yet. Manual fan duty independent of scheduler.
- Local protocol extension on existing UDP 42100/42101: old signed response remains accepted for reset verification only. Revised signed body `SUPH1 R AWG1 CHALLENGE BOOT UPTIME RESET_HEALTH PRODUCTION OPERATING_SECONDS` (append existing HMAC). Production READY/ON/STANDBY eligible, OFF/UNAVAILABLE not eligible. SUP sends signed `SUPH1 C AWG1 CHALLENGE BOOT start|stop` with the last fresh accepted challenge, once per response. AWG common firmware must validate existing peer/key, exact boot/challenge, freshness and one-use, then dispatch on its controller loop. No repeated commands after successful UDP send; heartbeat is actual state, not send confirmation. Old AWG builds cannot receive site commands. Coordinate receiver with common AWG workstream.
- No automatic reset; existing manual reset policy/feedback and boot verification retained. On-demand OTA only; old auto preference ignored. MQTT pauses for HTTPS using existing shared lease. No release or hardware validation yet.

## SUP1 80101 commissioning correction
- 80001 repeatedly returned SHT I2C timeout/NACK on the assembled board. 70001 did not acquire SHT/SD data, so its absence of errors is not a sensor comparison. The standalone board test had succeeded.
- SUP1-only candidate checks both SHT31 addresses (0x44/0x45) and, if necessary, the reversed orientation of the two dedicated I2C pins at 100 kHz. Locks the discovered configuration only after valid CRC-checked temperature/RH; reports actual pins/address, unavailable/recovered, retries normally. Retain documented pin map until observed confirmation, then remove unnecessary fallback if appropriate. Suppress only ESP-IDF i2c.master log tag; actual sensor health remains visible. SD logging failure is unresolved pending integrated observation. No reset or scheduling policy changes. Hardware validation pending.

- Integrated 80101 bench result: SHT31 detected SDA=17 SCL=16 address=0x44, 15.45 C / 63.82% RH. Pin map corrected and temporary scanning removed in source for next consolidated build. No need to reflash a working 80101 just for this cleanup. SD failure and unavailable earth temperatures remain to be investigated; confirm attached hardware and inventory first.

## SUP1 80201 integration correction
- 80101 bench: SHT confirmed, SD mount/append successful (`sd_ok=1`, errors=0), both NC inputs resting and no latched fault. All three earth ROMs recognized; inlet and 60 reported unsupported power, 120 external power, all invalid because driver blocked whole-bus conversion. Mixed-bus JFAN fallback individually converts only externally powered probes, does not attempt parasite conversion. AWG JTMP behavior unchanged. Physical sensor power mode and bus stability remain unverified. Blank ESP showed reset policy storage_ok=0 because read-only open cannot create namespace; initialize missing policy OFF in writable namespace, preserve malformed policy fault behavior and existing credentials. Include confirmed SHT pins and remove temporary scan. No hardware results for 80201 yet.

- 80201 integrated bench observation: boot and NVS policy storage OK, both NC feedback inputs resting, no latched fault, SHT 15.28 C / 64.47% RH, SD six successful health operations and zero errors, earth120 14.81 C while inlet/60 unavailable. User confirms three DS18B20 probes spliced in parallel along 150 ft CAT5; historical readings sporadic. Earth gradient monitoring is optional, not a scheduling dependency; defer bus improvements to field work. Continue Wi-Fi, MQTT, fan and local network integration. No reset pulse, field or OTA validation implied.

## HMI1 20301 mounting correction
- User confirmed HMI1 20201 already running and display mounted upside down; landscape rotation 1 -> 3 (180 degrees). Diagnostics report actual rotation. Use a separate orientation-specific touch calibration key; old calibration and Wi-Fi/MQTT/LAN settings remain intact. Run `touch cal` once after installing; verify screen and touch. No telemetry/protocol changes or hardware validation yet. SUP1 fan standalone test accepted by user; no repeat bench fan test needed at this stage.

- 20301 first CI attempt failed before compilation in all matrix jobs: HMI publication test hardcoded 20201/0.2.2. Match declared version header, consistent with existing SUP/AWG publication tests; retain cross-target/hash tests. Add persistent USB `rotation 1` / `rotation 3` (reboot applies), `rotation status`; use old rotation-1 touch calibration and distinct rotation-3 key. Default 3. Reuse 20301 because failed attempt produced no artifacts. No hardware validation yet.

- HMI1 20301 bench observation: user confirms rotated display and touchscreen work after `touch cal`. Continue local network integration. No field validation.
