"""Prepare a publishable app image and manifest from a successful CI build; never deploy."""
from pathlib import Path
import hashlib, re, shutil, sys
app=sys.argv[1]; folder=Path(sys.argv[2])
if app not in ('AWG1','AWG2','SUP1','HMI1','PMON','BMON'): raise SystemExit('Unsupported OTA device')
config=Path({'BMON':'apps/BMON/BmonVersion.h','SUP1':'apps/SUP1/SupVersion.h','HMI1':'apps/HMI1/HmiVersion.h','PMON':'apps/PMON/PmonVersion.h','AWG1':'apps/AWG1/AwgVersion.h','AWG2':'apps/AWG1/AwgVersion.h'}[app]).read_text()
version=re.search(r'VERSION\[\]="([A-Za-z0-9._-]+)"',config).group(1)
build=int(re.search(r'BUILD=(\d+)',config).group(1))
for p in Path('.').rglob('PrivateConfig.h'):
    raise SystemExit(f'Refusing to prepare OTA bundle with private build config: {p}')
src=folder/f'{app}.ino.bin'; data=src.read_bytes()
if not data or data[0]!=0xe9 or len(data)>1966080: raise SystemExit('Invalid application image or size')
name=f'{app}_{version}.bin'; dest=folder/'ota-publish';dest.mkdir(exist_ok=True)
shutil.copyfile(src,dest/name)
(dest/'manifest.txt').write_text(f'schema=1\ntarget={app}\nversion={version}\nbuild={build}\nfile={name}\nsize={len(data)}\nsha256={hashlib.sha256(data).hexdigest()}\n',encoding='ascii')
print(f'Prepared {dest}; manual publication only, no automatic deployment')
