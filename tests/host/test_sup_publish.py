"""Exercise real tooling with synthetic ESP image bytes, never publish to GitHub."""
from pathlib import Path
import tempfile, subprocess, sys, shutil, re
sys.path.insert(0,'tools')
from publish_ota import publish, read_manifest
root=Path.cwd()
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp); (p/'tools').mkdir(); (p/'apps/SUP1').mkdir(parents=True); (p/'libraries/SueloCore/src/config').mkdir(parents=True)
    for name in ['tools/make_ota_manifest.py','apps/SUP1/SupVersion.h','libraries/SueloCore/src/config/OTAConfig.h']:
        shutil.copyfile(root/name,p/name)
    for device in ('AWG1','SUP1'):
        folder=p/'build'/device; folder.mkdir(parents=True); (folder/f'{device}.ino.bin').write_bytes(b'\xe9test-image')
        subprocess.run([sys.executable,'tools/make_ota_manifest.py',device,str(folder)],cwd=p,check=True)
        out=folder/'ota-publish'; m=read_manifest(out/'manifest.txt',device)
        header=p/('apps/SUP1/SupVersion.h' if device=='SUP1' else 'libraries/SueloCore/src/config/OTAConfig.h')
        assert m['build']==re.search(r'BUILD=(\d+)',header.read_text()).group(1)
        assert m['version']==re.search(r'VERSION\[\]="([A-Za-z0-9._-]+)"',header.read_text()).group(1)
        distribution=p/'dist'; distribution.mkdir(exist_ok=True); publish(out,distribution,device)
        assert (distribution/device/'manifest.txt').read_bytes()==(out/'manifest.txt').read_bytes()
        if device=='SUP1':
            try: publish(out,distribution,'AWG1')
            except ValueError: pass
            else: raise AssertionError('cross-device publication accepted')
    print('PASS SUP1 and AWG1 independent version and publication paths')
