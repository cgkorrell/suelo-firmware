#!/usr/bin/env python3
"""Read-only HMI1 LAN protocol bench simulator. Never connect to equipment controls."""
import argparse,getpass,hashlib,hmac,re,socket,time

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--device',choices=['SUP1','AWG1','AWG2','PMON'],default='AWG2');p.add_argument('--hmi-ip',required=True);a=p.parse_args()
    key=getpass.getpass('64 lowercase hex test key: ')
    if not re.fullmatch('[0-9a-f]{64}',key):p.error('invalid key')
    key=bytes.fromhex(key);start=time.monotonic()
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
        s.bind(('0.0.0.0',42200));print('SIMULATOR ONLY: '+a.device+' UDP 42200',flush=True)
        while True:
            data,peer=s.recvfrom(256)
            if peer!=(a.hmi_ip,42201):continue
            m=re.fullmatch(rb'HMIT1 Q (SUP1|AWG1|AWG2|PMON) ([0-9a-f]{32})',data)
            if not m or m[1].decode()!=a.device:continue
            payload=f'device={a.device} version=0.0.1-sim build=1 uptime_s={int(time.monotonic()-start)}'
            if a.device=='SUP1':payload+=' armed=0 remote=0 mask=0 fault=0 lifetime_awg1=0 lifetime_awg2=0'
            elif a.device=='PMON':payload+=' schema=1 state=CHARGING soc_pct10=870 solar_w=1840 load_w=350'
            else:payload+=' schema=1 state=STANDBY temp_c10=216 rh_pct10=680 water_ml_today=1820'
            body=f'HMIT1 R {a.device} {m[2].decode()} {payload}'.encode('ascii');s.sendto(body+b' '+hmac.new(key,body,hashlib.sha256).hexdigest().encode('ascii'),peer);print('Answered HMI1; simulated data',flush=True)
if __name__=='__main__':
    try:main()
    except KeyboardInterrupt:pass
