# Engineering backlog — after HMI1 build 10001

| Priority | Work | Status / acceptance criteria |
|---|---|---|
| P1 | ARCH-001/007/008 | Core 0.6.0 metadata, changelog, guarded overlay, compatibility policy; this package, pending CI/merge |
| P1 | ARCH-002/003 | Five-device compile + PR workflow in place; enforce remote branch protection manually |
| P1 | ARCH-004/005/011 | CI artifact provenance and release inventory; record qualified HMI1 binary hash and tag approved sources; this package pending CI |
| P1 | ARCH-006 | Decouple AWG1/AWG2 identity in next AWG2 release; preserve existing AWG1 behavior |
| P1 | AWG2 | Consolidated heartbeat responder (SUP1 UDP protocol) + authenticated read-only LAN telemetry producer (HMI1 UDP protocol); qualify real target boot and no unintended reset |
| P1 | SUP1 | Sanitized token-free local telemetry producer, accumulated token handling/disarm improvements, real AWG2 reboot verification; retain AWG1 service lock until planned maintenance |
| P1 | ARCH-012/013 | Check selected local Arduino library paths, preserve old APIs with regression compilation and targeted tests |
| P1 | NET | DHCP reservations, actual WAN loss and local operation integration |
| P2 | PMON | Version/build identity and measured power telemetry; keep hardware disabled until qualified |
| P2 | HMI1 | LAN-first defaults, persistent MQTT disable, local touchscreen OTA, improved proportional/antialiased typography, optional MQTT only; smoke tests |
| P2 | ARCH-009/010 | Runtime dependency provenance and protocol/NVS schema versions in next substantive releases |
| P2 | AWG1 | Integrate qualified AWG2 capabilities in planned maintenance, leave operating unit unchanged now |
| P2 | Field | OTA interrupted download, corrupted images, power interruption, rollback, cold-start and endurance qualification as applicable |
| P3 | HMI1 | Optional microSD/audio/expansion tests |

HMI1 build 10001: essential bench tests passed, real controller telemetry/WAN outage/actual OTA not yet qualified. SUP1 build 50001: principal bench tests passed, field qualification pending. Use consolidated builds and risk-proportionate manual tests.

## AWG2 build 60001 candidate

- P1: Verify actual SD wiring, mount/test, enable persistent journal. AWG1 SD previously qualified; AWG2 reader physically installed, firmware integration pending.
- P1: Qualify actual AWG2-to-SUP1 heartbeat and physical reboot, then HMI1 local telemetry. No automatic target restart requests enabled.
- P2: Display calibrated HX711 mass (`hx_g`) on HMI1, then implement validated cumulative production across drainage/tare; tipping-bucket inputs remain disabled.
- P2: Preserve AWG1 independent identity; no deployment of regression builds under previously used IDs.
