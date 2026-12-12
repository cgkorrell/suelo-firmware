# SueloCore changelog

## 0.6.0 — proposed baseline, December 2026

Baseline incorporates the shared OTA compatibility restoration merged in HMI1 PR #1. The earlier AWG2 commissioning revision inadvertently reverted the SUP1 OTA interfaces.

- Both legacy AWG and independent-device `OtaPollService::begin` interfaces are retained.
- `completedChecks`, `candidateBuild` and independent-build `OtaInstaller::start` are available again.
- HMI1 is a supported independent OTA target.
- All five application compilation checks passed on the HMI1 PR. Runtime tests of rebuilt AWG/PMON/SUP1 images are not implied.
- This version-management package changes library metadata, documentation and build/release tooling only. It does not alter runtime C++ or deployed firmware.

The library version applies to the source baseline after this package passes CI and is merged/tagged. Historical binaries are not retroactively relabeled. Earlier library metadata said 0.5.0 across multiple different source revisions; use exact commit and binary hashes to distinguish them.
