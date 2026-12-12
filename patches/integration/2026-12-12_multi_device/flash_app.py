#!/usr/bin/env python3
"""Flash a selected CI application only; AWG1 deliberately excluded pending service release."""
import argparse,hashlib,pathlib,subprocess,sys
versions={'AWG2':('0.6.3','60301'),'SUP1':('0.6.0','60001'),'HMI1':('0.2.2','20201')}
p=argparse.ArgumentParser();p.add_argument('--device',choices=versions,required=True);p.add_argument('--port',required=True);p.add_argument('--confirmed-app0',action='store_true');p.add_argument('--outputs-isolated',action='store_true');a=p.parse_args()
if not a.confirmed_app0:raise SystemExit('Verify current device identity, running app0, 1966080-byte application slot before flashing.')
if a.device!='HMI1' and not a.outputs_isolated:raise SystemExit('Physically isolate equipment/relay outputs and confirm automatic reset/OTA off before flashing. Flag is an operator acknowledgment, not a hardware check.')
v,n=versions[a.device];root=pathlib.Path(__file__).resolve().parent.parents[2];b=root/'builds'/a.device/(v+'_'+n);image=b/(a.device+'.ino.bin');data=image.read_bytes();m=dict(x.split('=',1) for x in (b/'ota-publish/manifest.txt').read_text().splitlines() if x)
if m.get('schema')!='1' or m.get('target')!=a.device or m.get('version')!=v or m.get('build')!=n or m.get('file')!=a.device+'_'+v+'.bin' or not data or data[0]!=0xe9 or len(data)>1966080 or m.get('size')!=str(len(data)) or m.get('sha256')!=hashlib.sha256(data).hexdigest():raise SystemExit('Artifact validation failed; no flash attempted.')
print('Verified',a.device,v,n,'SHA-256',m['sha256'],flush=True)
subprocess.run([sys.executable,'-m','esptool','--port',a.port,'--baud','460800','write-flash','0x10000',str(image)],check=True)
