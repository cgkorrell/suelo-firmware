# Firmware release inventory — initial record

As of the HMI1 PR #1 merge, December 2026. Distinguish source, qualified candidates, OTA manifests and actual installed devices. `Unknown` means not verified; no assumption that compiled source equals deployed image.

| Component | Known identity | Qualification / deployment evidence | Source commit / hash |
|---|---|---|---|
| HMI1 | 0.0.1 / 101 | Hardware test completed; microSD deferred; superseded on screen | Unknown |
| HMI1 | 0.1.0 / 10001 | Installed on COM9; binary size matches GitHub output (exact installed binary hash not independently verified); essential LAN simulator tests passed; MQTT not needed, real LAN producers and actual OTA pending; PR #1 merged | Image 1,282,160 bytes; exact SHA and CI run ID to record from downloaded artifact; not published in supplied OTA snapshot |
| SUP1 | 0.5.0 / 50001 | Principal bench tests passed; dedicated Dev Kit; field and real target boot verification pending | OTA manifest snapshot SHA-256 `19fbbe2b80f03218910ff2e21af7b5198c20d82f8844d10a98bd0001235a083b`; 1,202,992 B; exact source SHA unknown |
| AWG1 | 0.5.0-rc1-fix4 / 50005 | Operating ZAF; supplied OTA manifest identity, installed version not reconfirmed here | OTA snapshot SHA-256 `34b802b1b525978924b3d9006b76a1ff4c9677a716807316b29b63e405f1e768`; 1,278,256 B; exact source SHA unknown |
| AWG2 | source 0.5.0-rc1-fix4 / 50005 | Commissioning source; installed identity not verified here; no AWG2 manifest in supplied snapshot | Unknown |
| PMON | unversioned scaffold | Compilation only; operational qualification pending; not an OTA target | Unknown |
| SueloCore | proposed 0.6.0 | Compatibility restored by HMI1 PR; tag after this package merges and main CI passes | Record exact merged SHA and core tree |

The OTA inventory above is from the earlier supplied distribution snapshot at `084065401db4a0421289c1af24e9adefeb8a8859`; it is not a live view. Rebuilt SUP1 in HMI1 CI was 1,203,024 B, different from the published build 50001. **Do not publish it under build 50001.** HMI1's already-installed candidate must likewise not be silently replaced with different bytes under build 10001.

## New release record (copy per approved release)

- Device / version / build:
- Exact source commit and tag:
- Core version / tree SHA:
- CI run ID / attempt / artifact:
- Image bytes / SHA-256:
- Toolchain and FQBN (see provenance):
- Bench qualification evidence / outstanding risks:
- Approval date / approver:
- Published OTA commit (or USB only):
- Installed identity / date / observed diagnostics:
- Previous qualified release and recovery plan:
