# Foundation 0.3.0-rc3 — cloud telemetry bench release

## Scope and prerequisites
Apply over rc2. Use ESP32 Arduino 3.3.0, 4 MB flash, Minimal SPIFFS OTA layout, Core Debug None. AWG1 and AWG2 now use **115200 baud**, newline. PowerMonitor unchanged. Keep compressor/mains/actuators isolated for initial tests. NVS Wi-Fi/HX records remain unchanged. Cloud URL and key are saved in NVS; no secrets in CI. Cloud sending is disabled at each boot until explicitly enabled or a test requested. Ordinary app OTA is not implemented yet.

## Create and deploy receiver
1. Create a blank Google Sheet named SUELO — Field Engineering Telemetry (or use the previously created blank sheet). Open Extensions > Apps Script. Replace editor content with cloud/Code.gs. Save.
2. Generate a private random key locally using PowerShell:
   `$b = New-Object byte[] 32; $r = [System.Security.Cryptography.RandomNumberGenerator]::Create(); $r.GetBytes($b); $r.Dispose(); -join ($b | ForEach-Object { $_.ToString('x2') })`
3. In Apps Script Project Settings > Script properties add `SUELO_KEY` with the resulting 64 lowercase hex characters. Do not share the key or put it in source. Run `setup` from the editor and authorize spreadsheet access. This binds the spreadsheet ID and creates tabs. AWG1/AWG2 have actual headers; other tabs are placeholders. Existing conflicting headers cause setup failure rather than overwrite.
4. Deploy > New deployment > Web app; Execute as Me, Who has access Anyone (anonymous). Copy the URL ending `/exec`, not `/dev`. If your Workspace policy disallows anonymous apps, stop and use a different supported endpoint design. The spreadsheet itself need not be publicly shared. The endpoint accepts requests only with the configured secret; unauthenticated requests can still consume invocation quota. Rotate the key if exposed. The secret is shared by the AWG devices for this bench release; per-device authorization is future work.
5. Open the /exec URL in a browser: expect `SUELO telemetry v1`. This only confirms deployment, not authenticated ingestion.

## Firmware
Extract update over repo, commit only source/docs, run CI all three builds; do not commit generated builds or PrivateConfig.h. USB upload AWG1. Set serial monitor to 115200/newline. Verify version, memory, wifi status, time status, zaf stats, hx status, serial stats. Existing Wi-Fi NVS should survive. Wait for fresh standby before saving cloud config.

Enter (replace placeholders locally; do not send keys in chat):
```
telemetry off
sheets url https://script.google.com/macros/s/YOUR_DEPLOYMENT_ID/exec
sheets key YOUR_64_LOWERCASE_HEX_KEY
sheets save
```
Expect `Sheets saved; reset to apply`. Reset via EN. After Wi-Fi/NTP, run `telemetry off`, `sheets status`, `sheets test`. Wait for `acked=1`, `http=200`, `failures=0` (transient failures may recover). Confirm a single new row in AWG1 with a valid UTC timestamp, matching sensor readings, and blank hx_grams if uncalibrated. `sheets test` can also send queued records. `sheets on` samples immediately then every 60 seconds; first batch sends immediately if no prior acknowledgment, thereafter sends five records at a time. `sheets off` stops automatic samples/retries; an in-flight request may finish. Queue remains in RAM until reset. Retry interval 30 seconds, one retained batch at a time; max 60 queued plus 5 pending. New records are dropped when full (counter); no samples recorded before initial NTP, tracked separately. Reset loses buffered data. No SD persistence, event logging, PowerMonitor ingestion, dashboard calculations or automatic restart upload in rc3.

## Regression
- Observe 10 minutes with automatic Sheets on; inspect five-row batches and no duplicates. Compare `memory`, `sheets status` and `zaf stats` before/after HTTPS. TLS minimum is system-wide low-water mark, not isolated request consumption. Verify fresh sensor reports and no ZAFRO fault/drop; check command response using `CMD seq=... uptime_ms=...` and `serial stats`. Lower baud can increase blocking under heavy logging; test with telemetry off first, then on. No guarantee of real-time isolation on dual core. Keep raw logging off except debugging; changed frames still log.
- Disconnect AP or internet for 6+ minutes, observe queue grows after first NTP. Reconnect and confirm queued records drain, timestamps remain acquisition times, no duplicate rows. Retry dedup checks last 100 rows per device under a script lock; this is for one FIFO writer per device, not arbitrary historical replays. Do not edit/reorder active telemetry tabs. Server acknowledges only after write and flush. A malformed record can block later rows; stop and inspect rather than silently discard. 
- Test bad key if desired on a separate deployment or in standby; should show no new rows, failures increase even with HTTP 200, no insecure fallback. Restore correct key before normal use. Never publish logs of secrets.
- Check physical flash/slot sizes 4194304/1966080/1966080, compile sizes and 85% warning. Test manual ZAFRO commands only with compressor isolated. HX persistence test remains deferred until bucket can be emptied.

## Design constraints
Shared transport uses HTTPClient + NetworkClientSecure and a small set of Google Trust Services R1–R4 and GlobalSign trust roots from the build host CA store. No setInsecure. Google ContentService redirects POST response to a one-time googleusercontent URL; follow only the expected HTTPS host/path with GET, never re-POST the secret. Response size bounded to 159 bytes; transport has connect/read/handshake timeouts, not a hard end-to-end deadline. Other OTA hosts will require their own trusted roots or an approved bundle. Firmware accepts only an exact application acknowledgment matching the last record ID and batch count. Server key and device URL are not logged by firmware, but stored in unencrypted NVS; serial terminal can retain commands. Local compiled Wi-Fi fallback from rc2 remains if present; use NVS-only production build later. 

Schema: 26 columns including record ID, UTC, uptime, sensor readings, raw and calibrated HX, reported ZAF state, PWM duty and heap. Invalid/unavailable data becomes blank. Fan code 0 low/1 medium/2 high. Relay state is controller report, not independently measured. No mode selection, automatic compressor control or changes to ZAFRO driver. Cloud schema version 1, AWG1 and AWG2 only. At 1 row/minute/device, two AWGs generate ~75,000 populated cells/day; plan workbook rotation before spreadsheet capacity is reached, taking allocated grid size into account.

## Test evidence
Host receiver tests (`node tests/cloud/test_receiver.js`) and existing C++ ZAFRO host regression passed. Actual ESP32 compiler, deployed Apps Script, HTTPS connectivity, queue retry, serial timing and hardware are not tested here. CI and bench acceptance required. No automatic deployment.
