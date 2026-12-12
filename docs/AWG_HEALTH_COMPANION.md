# Optional AWG-side heartbeat integration

SUP1 50001 can poll an authenticated local responder. The companion header is included, but no AWG controller or shared AWG version is changed by this overlay. Do not publish or update AWG1 just to test this release. First qualify SUP1 with the PC simulator, then integrate the responder in the next planned AWG functional release. The patch was generated against `Development.zip`'s BenchAWG.h (AWG version 0.5.0-rc1-fix4 / build 50005 in that archive); your actual current AWG code may be newer. Review differences and merge manually if needed. No changes to AWG actuator policy are intended. The added service is called after protocol-pair servicing and before logging; measure actual maximum loop latency and memory under combined load.

To inspect whether the patch matches (optional PowerShell in repository root):

```
git apply --check docs/AWG_health_companion.patch
```

Only after reviewing the patch, applying it (or merging manually), and assigning a new AWG version/build higher than the currently deployed one should you commit and push via GitHub Desktop. Test on AWG2 first with the compressor/mains isolated. Do not publish AWG1 under an already published build number. Actual target compile and field testing have not occurred.

On AWG2 serial in confirmed standby (no active AUTO, maintenance, fan test or pending ZAF command):

```
sup health peer 192.168.1.224 KEY
sup health status
```

On SUP1 serial while disarmed:

```
health awg2 AWG2_LAN_IP KEY
health status
```

Use a different 64-character random hex key for each real target. Both machines need stable LAN addresses. The responder is read-only on the network: it never accepts network actuator commands. `sup health request` is a local bench request for 60s; it emits RESTART_SAFE only while verified standby and idle; `sup health cancel` clears it. It is not an autonomous AWG recovery policy. `sup health clear` removes the stored peer and key (standby required). Do not enable SUP1 watchdog in production until end-to-end safe-state tests are complete. Normal monitor-only mode is sufficient to verify observed target reboots after manual reset. The response OK reports reachability of the AWG application loop, not process health. Any future richer health status should be separately validated.
