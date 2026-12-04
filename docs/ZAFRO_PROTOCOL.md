# ZAFRO protocol — 0.2.0 integration candidate
Source: SUELO_ZAFRO_Controller_v1_2(2).ino, supplied December 4, 2026. The source labels itself disconnected-compressor bench only. This port is not qualified for live refrigeration.

ESP TX GPIO32, RX GPIO35. Idle HIGH; header LOW 4446 us / HIGH 2223 us; MSB first; LOW 247 us then HIGH 247 (0) or 741 (1); end LOW 247 / HIGH 300 / LOW 494 / idle HIGH. RX 292 or 294 edges; gap 12000 us. Checksum = 0x5A + all preceding bytes modulo 256. Heartbeat every 3830000 us, paired heartbeat 39500 us from command start. Stale after 6000 ms, ACK timeout 3500 ms. No blind retry on timeout. Heartbeats continue when disarmed; disarm is not a shutdown.

| Command | Bytes |
|---|---|
| Heartbeat | 30 00 8A |
| Power toggle | 30 69 F3 |
| Factory fan cycle | 30 67 F1 |
| Mode cycle | 30 68 F2 |
| Inhibit compressor | 30 6C F6 |
| Release compressor | 30 6D F7 |

Light and direct Auto Humidity selection intentionally omitted. Auto mode still decoded if reported. Release permits rather than forces refrigeration. No direct compressor GPIO.

Status: 18 bytes, 90 prefix, checksum byte 18. One-based B06 82 ON / 40 standby; B07 mask 04 relay (gated by ON), 02 lockout; B08 01 auto, 02 dry, 04 basement, 08 living, 10 continuous; B05/B09 (B09 masked 7F) 24/21 low, 22/22 medium, 21/24 high; B10 mask 10 bucket candidate; B11 masks 80 inhibit / 40 permission; B12 target RH, B13 measured RH. B04 mask 04 defrost indicator candidate, not confirmed. Raw frame exposed.

Port changes: instance-owned interrupt buffer using attachInterruptArg; public status and request API; release acknowledgment additionally requires permission bit (verify on disconnected-compressor bench); one command/goal at a time; ordinary standby request supersedes pending unsent goals, but cannot undo a transmitted command and is not an emergency stop. Timing uses original blocking pulse encoder. No automated thermal policy. Stale/timeout disarms commands, not equipment. Factory protection behavior must be verified before live operation.

RC1 integration prioritizes a pending paired heartbeat before draining the RX ring or sampling sensors; acknowledgments require a frame beginning no earlier than command start. Unchanged state and periodic heartbeat do not cause raw console output unless raw logging enabled. This is software scheduling, not verified waveform timing under load. GPIO32 TX / GPIO35 RX are from ESP perspective. No light or direct Auto Humidity command. Original experimental thermal advisories deliberately excluded from the driver and not implemented as automatic control.
