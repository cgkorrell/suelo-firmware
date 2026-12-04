# Manual AWG operation — RC1 qualification

## What is enabled
ZAFRO begins sending its ordinary heartbeat automatically (first after ~300 ms). State-changing commands are disarmed until `zaf arm`. There is no automatic power-on command, but heartbeat/disarm do NOT guarantee the appliance is off: retained OEM state may matter. Start with compressor/motor power isolated and a physical means of disconnecting power. GPIO16 remains high impedance until explicitly commanded; physical airflow at high impedance is not established. PWM percentage is the ESP pin duty, not verified motor speed; polarity and starting behavior must be measured. The PWM command is held until changed, released or reset, rather than expiring after 30 seconds. No compressor safety system or automatic control has been qualified.

## Serial commands (921600 baud; newline)
| Command | Meaning |
|---|---|
| `help`, `status`, `inventory` | Menu, telemetry, ROM identities |
| `telemetry on`, `telemetry off` | Periodic report every 2 seconds on/off |
| `zaf status`, `zaf stats` | Decoded state and counters |
| `zaf raw on`, `zaf raw off` | Raw protocol logging |
| `zaf arm`, `zaf disarm` | Enable/disable manual state requests, not a shutdown |
| `zaf power on`, `zaf power off`, `zaf power toggle` | State-based or native toggle |
| `zaf comp inhibit`, `zaf comp release` | Request inhibit or permission (not forced start) |
| `zaf fan low`, `zaf fan med`, `zaf fan high`, `zaf fan cycle` | Factory fan settings |
| `zaf mode dry`, `zaf mode basement`, `zaf mode living`, `zaf mode continuous`, `zaf mode cycle` | Factory modes |
| `fan arm`, `fan 0` through `fan 100` | AWG1 raw GPIO duty, not actual airflow |
| `fan release` | Release PWM after confirmed standby; actual fan state not guaranteed |
| `stop` | Request standby; needs armed fresh state; keeps PWM unchanged; verify status; NOT emergency stop |
| `tare`, `hx tare`, `cal GRAMS` | Existing volatile HX calibration |
| `bind ROLE ROM`, `unbind ROLE` | Existing registry commands |

`REQUEST ACCEPTED` means queued goal, not confirmation. Wait for ACK and final reported state / busy=0 before next command. A 3.5 s ACK timeout disarms and does not retry a toggle. A stale status (>6 s) disarms, but the heartbeat continues. `stop` can supersede unsent goals but cannot undo a sent command or guarantee shutdown if ACK fails. Use physical disconnect if necessary. Factory relay state is reported, not independently measured.

## Qualification sequence (compressor disconnected)
1. Compile all three apps via GitHub Actions. Verify AWG1 locally and upload to isolated ESP. Check startup, inventory and temperatures, raw HX and disabled peripheral messages. Confirm both required probes physically mapped and stable. No unexpected PWM or command frames at boot (heartbeat expected).
2. Connect the isolated ZAFRO logic interface with the factory UI removed, while compressor and motor power remain isolated. Check `zaf status` and `zaf raw on`: recurring 90-prefixed frames, valid checksum, no sustained drops/CRC errors. Verify idle HIGH and GPIO direction. Check heartbeat interval and paired waveform with a scope/logic analyzer if available.
3. `zaf arm`, then one command at a time: request standby, power ON, Continuous, inhibit, factory fan low/med/high, release, inhibit again, standby. Confirm ACK/status and no blind toggles. Regress timeout/stale behavior and reset with isolated loads. Verify compressor permission mask separately from relay and lockout. Confirm stop returns standby when healthy. Do not interpret `zaf disarm` as OFF.
4. AWG1 PWM, isolated low-voltage test load first: `fan arm` and duty steps 0/25/50/75/100. Verify polarity and frequency at actual output, reset state, hold behavior and response. Verify actual fan airflow with compressor isolated and appropriate electrical precautions. Do not assume 100% GPIO duty means maximum airflow. After standby confirmation, test `fan release`. AWG2 rejects PWM commands.
5. Before live refrigeration, verify factory restart/overload/defrost protections have not been bypassed, actual fan airflow is adequate, temperature sensors work with compressor running, and physical power disconnect is immediately accessible. Use qualified electrical/refrigeration help where required. No unattended operation. Start under factory protections and normal airflow; observe telemetry and physical operation. A permission release does not guarantee immediate start. Avoid changing airflow below factory requirements or short cycling. No live test has been performed by this release author.

## Deferred
SD cards, JFAN, tipping bucket (wiring not confirmed), full calibration storage, network/OTA/Sheets, automated thermal/humidity logic, PowerMonitor. Candidate bucket/defrost bits are not safety inputs. Root cause of JFAN temperature faults remains open.
