from pathlib import Path
import tempfile, subprocess, shutil, sys, hashlib
sys.path.insert(0,'tools')
from publish_ota import publish, read_manifest
root=Path.cwd()
with tempfile.TemporaryDirectory() as td:
    p=Path(td); (p/'tools').mkdir(); (p/'apps/HMI1').mkdir(parents=True)
    for f in ['tools/make_ota_manifest.py','apps/HMI1/HmiVersion.h']: shutil.copyfile(root/f,p/f)
    build=p/'build'; build.mkdir(); (build/'HMI1.ino.bin').write_bytes(b'\xe9hmi-test')
    subprocess.run([sys.executable,'tools/make_ota_manifest.py','HMI1',str(build)],cwd=p,check=True)
    dist=p/'distribution';dist.mkdir();src=build/'ota-publish';m=read_manifest(src/'manifest.txt','HMI1')
    assert m['build']=='10001' and m['version']=='0.1.0'
    publish(src,dist,'HMI1');assert (dist/'HMI1'/m['file']).read_bytes()==b'\xe9hmi-test'
    for other in ('SUP1','AWG1','AWG2'):
        try:publish(src,dist,other)
        except ValueError:pass
        else:raise AssertionError('cross-target accepted')
    (src/m['file']).write_bytes(b'bad')
    try:publish(src,dist,'HMI1')
    except ValueError:pass
    else:raise AssertionError('bad hash accepted')
print('PASS HMI1 independent version, manifest, publication, cross-target and hash rejection')
