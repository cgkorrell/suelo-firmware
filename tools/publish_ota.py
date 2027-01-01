"""Validate a selected CI publication bundle; stage it in a checked-out distribution repo."""
from pathlib import Path
import hashlib
import re
import shutil
import sys


def read_manifest(path, device):
    pairs = [line.split('=', 1) for line in path.read_text(encoding='ascii').splitlines() if line]
    if len(pairs) != 7 or any(len(p) != 2 for p in pairs):
        raise ValueError('invalid manifest')
    m = dict(pairs)
    if set(m) != {'schema','target','version','build','file','size','sha256'}:
        raise ValueError('invalid manifest fields')
    if m['schema'] != '1' or m['target'] != device or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]{0,38}',m['version']):
        raise ValueError('invalid target or version')
    if m['file'] != f"{device}_{m['version']}.bin" or not re.fullmatch(r'[0-9]{1,10}',m['build']) or not 0 < int(m['build']) <= 4294967295:
        raise ValueError('invalid filename or build')
    if not re.fullmatch(r'[0-9]{1,10}',m['size']) or not 0 < int(m['size']) <= 1966080 or not re.fullmatch(r'[0-9a-f]{64}',m['sha256']):
        raise ValueError('invalid size or hash')
    return m


def publish(source, distribution, device):
    if device not in ('AWG1','AWG2','SUP1','HMI1','PMON','BMON'):
        raise ValueError('unsupported target')
    manifest=source/'manifest.txt'; m=read_manifest(manifest,device)
    binary=source/m['file']; data=binary.read_bytes()
    if len(data)!=int(m['size']) or data[0]!=0xe9 or hashlib.sha256(data).hexdigest()!=m['sha256']:
        raise ValueError('binary integrity check failed')
    dst=distribution/device; dst.mkdir(exist_ok=True)
    old=dst/'manifest.txt'; new=dst/m['file']
    if old.exists():
        prev=read_manifest(old,device)
        if int(m['build'])<int(prev['build']) or (int(m['build'])==int(prev['build']) and m!=prev):
            raise ValueError('non-increasing build; refusing to replace manifest')
    if new.exists() and new.read_bytes()!=data:
        raise ValueError('immutable binary name collision; use new version')
    if not new.exists(): shutil.copyfile(binary,new)
    shutil.copyfile(manifest,old)
    print(f"Staged {device} build {m['build']}; {len(data)} bytes; SHA-256 {m['sha256']}")


if __name__=='__main__':
    publish(Path(sys.argv[1]),Path(sys.argv[2]),sys.argv[3])
