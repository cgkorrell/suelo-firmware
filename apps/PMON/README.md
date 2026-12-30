# PMON — field integration candidate

Installed field baseline: 0.1.1 / 10101. Coordinated source candidate: PMON 0.1.2 / 10201, SUP1 0.8.9 / 80901, receiver v5, SueloCore 0.10.14. Compilation, bench/field validation and publication are separate; see GitHub Actions and the [operator command reference](../../docs/FIRMWARE_COMMAND_REFERENCE.md#14-pmon-field-integration-installed-011--10101-candidate-012--10201).

No wiring or acquisition-driver changes. UART0 uses GPIO3 RX and GPIO1 TX during the eight-second boot setup window at 19200 baud, then switches RX to GPIO27 for SW Victron. Use existing NVS Wi-Fi and dedicated PMON MQTT account. No secrets are embedded.

New local read-only telemetry uses the existing HMIT1 authenticated response format, HMI UDP 42200/42201 and independent SUP peer UDP 42100/42102. PMON cannot accept equipment commands. SUP1 live telemetry acquisition is read-only; keep scheduling off. HMI1 existing firmware can show total solar, bank SOC and inverter AC watts when available.

The old SD queue/checkpoints are preserved, but the retired legacy uploader is no longer used. New 60-second records use the shared SD journal, receiver v5 and PowerMonitor worksheet. Existing v3 envelope and ACK behavior are retained. Separate 33-column tab includes 23 power values; detailed cell/voltage/decoder diagnostics are available through MQTT rather than expanding the existing record width. Missing readings remain missing. Solar total requires both arrays fresh; known partial watts available in diagnostics and SUP feed. Battery bank SOC requires two fresh valid BMS peers; physical identity/dual-battery wiring still needs validation. Inverter watts remain provisional.

No OTA release has been approved or published. Candidate binary must fit the installed min_spiffs layout and pass existing integrity/provenance checks. First PMON OTA requires recovery access and explicit approval. Do not erase NVS or SD.

Field status Dec 30: SW Victron, isolated BMS1, local Wi-Fi, MQTT and SD reporting verified on 10101. SE wiring, battery 2 addressing, inverter calibration and first OTA remain outstanding.
