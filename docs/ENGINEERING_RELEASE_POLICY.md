# SUELO engineering release policy

## 1. Source and deployment boundaries

`suelo-firmware` is the source monorepo. `suelo-awg-ota` is the approved distribution repository. Compilation is not authorization to deploy. SUP1 is the exclusive supervisory reset authority. HMI1 remains noncritical, read-only and LAN-first; AWG1 may remain operating while the other devices are developed.

Use GitHub Desktop or the connected GitHub API: synchronize main; create feature/fix/chore branch; apply a guarded package or commit reviewed changes directly to that branch; review the diff; commit and push; check all five applications and host tests; qualify affected behavior; create PR; require successful checks; merge; synchronize main; verify main CI. Keep repository rules requiring PR, current checks and no force push/deletion on main when supported. Configure rules manually in GitHub (this package cannot alter remote settings).

## 2. Shared dependency contract

SueloCore uses independent semantic versioning (`library.properties` is canonical). Patch = compatible bug fix; minor = compatible features; major = breaking interface (even before 1.0, breaking changes require explicit migration). Changing tracked files in `libraries/SueloCore/src` requires increasing the library version and updating its changelog in the same PR. Do not reuse a published core version for different runtime source. Preserve original APIs/defaults unless an approved migration covers every consumer; use adapters/overloads. Never move hardware assignments or safety decisions into generic services without review. CI checks a PR's source delta and version against the PR base; all five applications compile on pushes/PRs. Compilation alone is not runtime compatibility. Changes to safety, actuator, storage, OTA or timing logic require proportionate hardware regression tests. Documentation and metadata changes alone do not require flashing devices.

## 3. Application identity and immutable releases

Device version/build is independent of the core. Once a binary has been distributed or installed as a qualified candidate, never substitute different bytes under its identity. Any subsequently released application built with changed executable inputs must have a new application version and monotonically higher build; never overwrite a versioned binary. A source merge, even of a shared-library change, does not request any device update. Tag approved exact source commits (e.g. `SUP1-v0.5.1-build50101`) and the core baseline (`SueloCore-v0.6.0`). Do not retroactively tag a guessed source revision as an exact historical release. Tags do not themselves publish OTA.

**Known debt:** AWG1 and AWG2 currently share `libraries/SueloCore/src/config/OTAConfig.h` for version/build, including legacy OTA service defaults. Decouple in the next consolidated AWG2 release, preserving AWG1 values and explicitly passing device identity to polling, installation and manifest generation. Test both targets and their published manifests; do not change this header just to advance one AWG. PMON currently has no independent firmware identity and no OTA publication target; add version/build before its operational release. This package intentionally does not alter their C++.

## 4. Provenance and publication

Each CI artifact includes `build-provenance.json`, `toolchain.txt`, `compile.log`, size report and image. Provenance records exact checked-out Git SHA, SueloCore Git tree and version, device identity if defined, FQBN, CI run/attempt, toolchain report/log digest and image SHA-256. PR merge-test SHAs are not release SHAs. Release the exact qualified artifact from a successful same-repository branch compilation, explicitly selected by run ID, device and qualified SHA-256 in the manual publication workflow. For a non-main artifact also select a successful main compilation run: the candidate must be its ancestor, that main commit must be an ancestor of the publication checkout, and only ordinary Markdown files under docs/ may differ between candidate and approving commits. Device identity, core tree/version, board configuration and toolchain report must match. PR merge-test artifacts are excluded. It verifies provenance against the selected run, image, and manifest; an immutable provenance sidecar is staged with the published binary. Manifest schema stays unchanged. Historical artifacts without provenance cannot use this revised workflow; do not invent historical provenance. Preserve CI artifacts locally if retention expires.

For each candidate: record exact artifact hash and source; qualify that artifact (USB or OTA). If main CI creates different bytes, promote the original qualified artifact using the checks above; never substitute the main rebuild. If source or build inputs differ, qualify a new candidate with a new identity. Preserve both CI run IDs and the qualified hash in the qualification record. Record actual installed version separately from distributed manifest and source. Explicit release approval is still required; successful CI does not enforce human hardware qualification. Automatic OTA on a device is its own opt-in setting.

Rollback: retain previous known-good binary and source/tag. Do not decrement a manifest build to force rollback; prepare an approved higher-build recovery release from verified code, or use authorized local USB recovery. Bootloader rollback must be independently qualified before relying on it.

## 5. Overlay management

Every package records its base commit (or explicitly identified reconstructed snapshot), added/modified/deleted paths, expected old and new file digests and tests. Use `apply_package.py` from the package directory, first without `--apply`, then with `--apply`. Do not overwrite shared files from an outdated ZIP. Installer checks the branch, clean tracked/untracked worktree, expected normalized file contents, and exact tracked core inventory before writing. If conflicts are reported, stop and reconcile against a new snapshot. No credentials, private config or flash backups in Git. Git review remains mandatory.

## 6. Qualification by risk

| Device | Required approach |
|---|---|
| SUP1 | Safety and reset interlocks, fault handling, OTA and physical reboot evidence for affected behavior |
| AWG1/AWG2 | Operational safeguards and affected hardware, sensor and control regressions |
| PMON | Measurement and relevant power-management verification before operational use |
| HMI1 | Brief smoke tests of affected features, stale-data handling and independence from control equipment |

Every new diagnostic report identifies device, version and build. Add core version/source provenance to runtime diagnostics during subsequent application updates; this package records provenance outside the binary to avoid changing firmware behavior.
