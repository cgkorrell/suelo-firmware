# ZAFRO protocol host regression
Run from repository root with a C++17 compiler:

```sh
g++ -std=c++17 -Wall -Wextra -Itests/host/stubs -Ilibraries/SueloCore/src tests/host/test_zafro.cpp libraries/SueloCore/src/drivers/ZAFRODriver.cpp -o /tmp/suelo-zafro-test
/tmp/suelo-zafro-test
```

The mock clock and digital edges exercise the actual ZAFRODriver encoder, decoder, acknowledgment and goal state machine with synthetic status frames. Covers heartbeat, invalid checksum rejection, known standby and arming, power transition, inhibit, release with lockout, factory fan and mode, standby, missing acknowledgment (no blind retry), stale status and recovery. The mocks do not model ESP32 interrupts, GPIO electrical characteristics, task scheduling, Arduino/ESP32 library APIs, the physical ZAFRO appliance or factory safety protections. No target compilation or hardware validation is implied.
