# rc4b-fix3 — latched maintenance authorization

Install over fix1 (30404) or fix2 (30406). Includes fix2 diagnostic changes. USB build 30408; publish test build 30409 by changing VERSION to 0.3.0-rc4b-fix3-test and BUILD to 30409 in OTAConfig.h. Use CI-generated binary and manifest. Do not USB-upload the test build.

Initial reported compressor-off confirmation (standby or acknowledged inhibit, idle command queue, known valid status) is required before the download. Recheck after writing the journal and grant a transaction-scoped atomic latch. No renewable 1-second lease and no fresh status requirement during download or activation. Existing maintenance command whitelist blocks state-changing serial commands; failure revokes authorization and retains failure latch. No fan or power commands added. Watchdog, transfer deadlines, SHA-256 and native image validation unchanged. This does not establish physical compressor shutdown or factory inhibit retention across reset. Test with compressor physically isolated; active-load qualification remains pending.

After USB upload: telemetry off; version; ota status; ota acknowledge; memory. Publish 30409; ota check; ota status. Once UPDATE_AVAILABLE, ota update. On success verify build 30409, app1 (if app0 initially), journal phase 2, NVS configuration, sensors. On failure capture ota status, memory, wifi status, zaf stats, serial stats before acknowledging/resetting. Error -210 now means explicit authorization revocation rather than time expiry. Other fix2 diagnostic codes unchanged.

Host source checks only; target compilation and bench testing required.
