# AWG local health and production requests — rev2 candidate (AWG 80201, SUP1 80301)

Existing authenticated health and HMI telemetry links retain their peer IPs and 64-character hex keys. SUP polls `SUPH1 Q DEVICE CHALLENGE`; AWG signs `SUPH1 R DEVICE CHALLENGE BOOT UPTIME HEALTH PRODUCTION OPERATING_SECONDS` with the existing HMAC-SHA256. Health OK/BUSY remains separate from production READY/ON/STANDBY/UNAVAILABLE (OFF reserved). `OPERATING_SECONDS` counts confirmed native relay time per boot, not lifetime. Legacy responses are monitor-only.

SUP uses the last fresh accepted heartbeat to send `SUPH1 C DEVICE CHALLENGE BOOT UPTIME start|stop HMAC`. AWG checks the configured peer IP/port, exact HMAC, boot, challenge, response uptime and age; each response uptime second allows one command at most. No other command or authority is introduced. The controller loop handles the request; the native status and local protection govern acceptance and timing. AWG 80201 requires SUP1 80301 for production commands. Keep scheduling off until both are installed and connected native power-on, inhibit, dwell, stop and failover are verified. Reset relay and watchdog policy unchanged. No automatic power-on on AWG boot.

Local provisioning (existing NVS settings persist): on AWG `health peer SUP_IP KEY` in confirmed standby, or `bench health peer SUP_IP KEY` on explicitly isolated bench; SUP `health awg1 IP KEY` / `health awg2 IP KEY`; `health status` on either device. HMI remains read-only.

The previous optional companion patch is historical and must not be applied to rev2 firmware.
