# SUELO 0.4.0-rc3 (40004)

Source overlay on rc2/40003. No GPIO, journal-format, checkpoint-format, Apps Script or credential changes. Existing zero-byte segments are preserved, skipped as empty (not counted as torn records). Do not erase or rename the existing files. Keep compressor physically isolated for qualification.

## Changes
- New segment: create in append mode, close, reopen read-only, check zero length, close, reopen append, check length, write and verify. Arduino ESP32 3.3.0 VFSFileImpl caches stat before creation and size() can return undefined metadata on a new writable handle. See https://raw.githubusercontent.com/espressif/arduino-esp32/3.3.0/libraries/FS/src/vfs_api.cpp. This is a source-supported likely explanation for -306, not proven on target.
- On-demand mount unchanged; journal jobs no longer recalculate volume capacity on every mount. Explicit `sd info` refreshes capacity. Separate last/max lock-wait and filesystem times in `SD_TIMING`; total job time remains available. Storage waiter gets preference over new HTTPS leases, not preemption of active connections.
- Retry backoff (30,60,120,240,300 seconds) independently for Sheets rows, events and GitHub poll; reset on success or Wi-Fi reconnect. WAN-only restoration may wait up to 5 minutes for a retry. No change to 60-second successful poll schedule. Local acquisition remains enabled.
- `diag` prints cached diagnostics in stages, with markers. `diag on` requests immediate and five-minute reports; `diag off` stops periodic reports. Runtime only, default off. Other output may interleave. `log normal` (default) suppresses ordinary successful journal and HTTPS service traces; `log quiet` additionally suppresses ordinary SD job completion; `log debug` restores verbose traces. Runtime only. Errors, ZAFRO state changes, explicit diagnostics and OTA events remain visible. Existing telemetry setting independent.

## Installation
Extract overlay into repository root, commit/push, confirm CI on all apps. Publish CI AWG1 binary and manifest from ota-publish to AWG1 distribution directory. Keep SD enabled, Sheets enabled, auto-install off. `ota check`, `ota status`, `ota update` after candidate 40004 appears. Existing Apps Script v3 unchanged.

## Bench acceptance
1. After OTA boot pass, run `diag`. Leave standby and verify normal operation for 10 minutes; `diag` again. No new journal errors/partial tails; verify prior data still replayable.
2. Disconnect WAN (or Wi-Fi). After ~10 minutes run `diag`. Reset only when SD idle. Keep network unavailable for at least 10 more minutes; run `diag`. Verify commits and no -306 after boot. Restore network, allow capped backoff and replay; `diag`. Verify old and new boot IDs and unique record IDs in spreadsheet. Unknown UTC remains blank by design.
3. After passing controlled reboot, with mains/actuator isolated, separately test intentional power interruption during journal activity on a backed-up test SD card. Never interrupt OTA flash writes. Verify no loss of already committed records or corruption of existing files, detect incomplete tail, conservative checkpoint recovery. A record in flight may be lost; FAT32 cannot guarantee transactional power-loss durability.
4. Endurance 24–72h, including outage and recovery. `diag` at beginning/end, inspect error counters and timings. Stop on new journal errors or growing backlog.

## Verification and limits
Host tests: SD mock stress, journal including stale new-file size and legacy empty file, cloud worker offline/reboot/lost ACK, retry backoff, receiver v1/v2/v3, OTA manifest/policy, HTTP body, publisher, ZAFRO. Target compile and physical validation pending. No changes to TLS trust or stacks. Exact persisted backlog count, timestamp reconstruction, deeper journal scaling tests, further TLS memory work and cache-header diagnostics deferred; do not consider field deployment complete. Mock tests do not reproduce real FAT32 power-loss behavior or task scheduling. Full-sheet duplicate reconciliation against actual SD contents remains outstanding.
