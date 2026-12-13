# SUP1 v0.7.0 — build 70001 qualification results

**Bench test date:** December 12, 2026 (Pacific time; December 13 UTC)  
**Source baseline:** `d181852a700740b6b64d45ed370cede429bc75d9`  
**Candidate branch:** `feature/sup1-build70001`  
**SueloCore:** 0.8.0 (unchanged)  
**Disposition:** Physical reset functionality qualified; CI/provenance and publication approval pending.

## Candidate identity

- Device: SUP1
- Firmware: 0.7.0 / 70001
- Reported application size: 1,209,680 bytes (61.5% of 1,966,080-byte slot)
- USB installation: application only; existing configuration preserved
- Exact candidate provenance and SHA-256: append from original `bench-SUP1` artifact below
- All five branch CI jobs: TO CONFIRM in GitHub Actions
- Local host regression and guarded installer tests: PASS (package qualification records)

## Bench results

| Test | Result | Evidence |
|---|---|---|
| USB install and identity | PASS | DEVICE=SUP1 VERSION=0.7.0 BUILD=70001 |
| Configuration and counter preservation | PASS | Wi-Fi, MQTT, health peers restored; lifetime AWG2 count initially 13 |
| Authenticated target health | PASS | Both peers fresh, zero authentication rejections in observed diagnostics |
| Policy OFF rejects both targets | PASS on retest | Four `target_not_allowed` responses, armed and disarmed; no pulse |
| AWG2-only authorization | PASS | Operator reported B1 passed; no AWG1 reset |
| AWG2 physical MQTT reset | PASS | Contact PASS; new target boot ID; VERIFIED; lifetime count 13 to 14 |
| Case-insensitive MQTT command | PASS | Operator reported B2 passed |
| Consumed-token replay | PASS | Operator reported B3 passed; no extra reset |
| Remote disarm | PASS | Operator reported B4 passed; REMOTE_DISARM event |
| AWG1 physical MQTT reset | PASS | Contact PASS; TARGET_BOOT VERIFIED; lifetime count 0 to 1 |
| Persistent dual-target policy | PASS | Mask 3 retained; auto-arm after startup guard; MQTT restored |
| Safe SUP1 restart | PASS in observed logs | Contacts resting at boot and after guard; no recorded pulses; target uptime consistent with no unintended reset |

## Relay measurements

| Target | Close latency | Open latency | Actuation duration | Reboot verification |
|---|---:|---:|---:|---|
| AWG1 | 7 ms | 20 ms | 1013 ms | VERIFIED |
| AWG2 | 8 ms | 19 ms | 1011 ms | VERIFIED |

AWG1 pre-reset boot ID: `f6b4dfb1202ff4ebab3cbd284ec60bfe`; post-reset: `48886fa5a36e6e38e6d97596b07c4403`.
AWG2 pre-reset boot ID: `7b7ca3eb43a3ee267909705a1b1a4346`; post-reset: `1cf6fbfb21ddcb05c7c94bf00343cfed`.

## Final observed state

- Persistent policy BOTH (mask 3), armed=1, remote=1, startup_ready=1.
- Both contacts RESTING, no persistent fault, lifetime reset counts AWG1=1 and AWG2=14; lifetime relay failures zero.
- Watchdog and automatic OTA installation OFF; OTA polling ON.
- AWG1 health OK; AWG2 health BUSY; both authenticated and fresh. This establishes controller responsiveness, not water production.
- Existing OTA manifest was build 50001, older than installed build 70001.

## Exceptions and limits

- Initial Test A produced an unexpected serial configuration-interlock response; no relay actuated. The exact commands passed on retest. Root cause not established; monitor recurrence.
- B1–B4 outcomes are operator-reported, corroborated where possible by subsequent diagnostics. Full MQTT transcript not supplied.
- HMI1 display smoke test and appliance-level safe-state confirmation were not separately documented in the supplied logs. Confirm if not already done; no HMI or AWG firmware change in this release.
- No new endurance, automatic watchdog or OTA installation qualification claimed. Earlier TLS allocation issue remains a separate backlog item.
- Physical tests establish reset capability, not autonomous restoration of water production.

## Release gate

Before OTA publication: confirm all five CI jobs and PR checks; merge to main; compare exact branch and main artifact SHA-256; follow `docs/ENGINEERING_RELEASE_POLICY.md` if they differ. Publish only a successful main CI artifact with matching qualified bytes and explicit approval. Preserve original artifact and logs locally. Do not replace an existing versioned binary with different bytes.

## Original candidate provenance

Append the original artifact's `build-provenance.json` and locally computed application SHA-256 here before committing. Do not insert guessed values.
{
  "build": 70001,
  "compile_log_sha256": "254beb36b32445efcefdb7549f1f9e39df6808a02a7d9f76681a427148f63e9d",
  "core_tree": "6095ea54125fd55147087ca66c4628af7740aa56",
  "core_version": "0.8.0",
  "device": "SUP1",
  "fqbn": "esp32:esp32:esp32:FlashSize=4M,PartitionScheme=min_spiffs,DebugLevel=none",
  "image_bytes": 1209680,
  "image_file": "SUP1.ino.bin",
  "image_sha256": "b37a7627d4db468be4bd57d8ff8d28b67d3e24b6ea6f3b26651d75ca7021d1dc",
  "ref": "refs/heads/feature/sup1-build70001",
  "repository": "cgkorrell/suelo-firmware",
  "run_attempt": "1",
  "run_id": "49074510218",
  "schema": 1,
  "source_commit": "e4a1e0ec55fc50d3eac6eee40210f92560528f61",
  "toolchain_sha256": "01a41f591f67914417391d25b0d9ececf620220afdbd1aaed5ae5a593b908339",
  "version": "0.7.0"
}

Algorithm       Hash                                      
---------       ----                                      
SHA256          B37A7627D4DB468BE4BD57D8FF8D28B67D3E24B...



