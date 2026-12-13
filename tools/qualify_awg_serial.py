import argparse, re, time, pathlib, sys
import serial
p=argparse.ArgumentParser();p.add_argument('--port',default='COM7');p.add_argument('--log',default='AWG2_60101_serial.log');a=p.parse_args()
checks=[('version',r'VERSION=0\.6\.1 BUILD=60101 CORE=0\.7\.1'),('telemetry off',r'Telemetry OFF'),('diag off',r'Periodic diagnostics OFF'),('log quiet',r'Service log QUIET'),('  version  ',r'VERSION=0\.6\.1 BUILD=60101 CORE=0\.7\.1'),('serial probe 0123456789 ABC xyz',r'SERIAL_PROBE PASS'),('serial stats',r'SERIAL commands=.*probe_matches=[1-9]'),('telemetry interval 10',r'Telemetry interval 10 s'),('ota status',r'OTA slots running='),('memory',r'(?i)running_slot')]
failed=0
with serial.Serial(a.port,115200,timeout=.15) as s, pathlib.Path(a.log).open('w',encoding='utf-8') as f:
    time.sleep(4);f.write(s.read(s.in_waiting).decode(errors='replace'))
    for cmd,pattern in checks:
        s.write((cmd+'\n').encode('ascii'));s.flush();end=time.monotonic()+3;data=bytearray()
        while time.monotonic()<end:data.extend(s.read(s.in_waiting or 1))
        out=data.decode(errors='replace');f.write('\n>>> '+cmd+'\n'+out);f.flush()
        ok=bool(re.search(r'CMD seq=',out) and re.search(pattern,out) and not re.search(r'Unknown command|line discarded|command locked',out));failed+=not ok
        print(('PASS' if ok else 'FAIL')+' '+cmd.strip())
        if cmd=='version' and not ok:break
print('Log:',a.log);sys.exit(1 if failed else 0)
