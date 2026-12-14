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

- Both old sketches call BenchAWG with different identity, PWM and SD default. New board pinouts supplied by the user differ only in the shown DS18B20 data pin (GPIO25 vs GPIO4); confirm actual common wiring before choosing. Exhaust SHT is currently addressed at 0x45; verify actual address.
- Preserve old NVS keys (ds_, hx_, wifi_, sheet_, awglan_, awgmqtt_, ota_ plus awcfg1/tempofs1 structures); do not erase flash or silently reinterpret calibration. Remove obsolete config fields from active behavior while preserving old binary layout or explicitly migrate.
- AutoAWGPolicy currently gates release on RH, selects fan from intake temperature, and requires intake validity. BenchAWG also checks intake/earth in OTA boot validation, MQTT diagnostics, LAN and Sheets; remove all active dependencies. Preserve existing reset-health OK/BUSY meaning when exposing coarse scheduling state.
- Current auto-on assumes native equipment powered/armed and fresh sensors; simple start must coordinate these existing commands rather than merely alias auto on. Current MQTT completion denotes dispatch, not actual acceptance.
- Temporary fan-only stress-test runtime retired on the common-AWG branch; retain normal native fan control. No integrated candidate yet.
