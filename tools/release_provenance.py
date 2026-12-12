"""Release metadata and CI policy; no device-side changes or deployment authority."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from publish_ota import read_manifest

DEVICES = ('AWG1', 'AWG2', 'PMON', 'SUP1', 'HMI1')
FQBN = 'esp32:esp32:esp32:FlashSize=4M,PartitionScheme=min_spiffs,DebugLevel=none'
CORE = 'libraries/SueloCore'
IDENTITIES = {'AWG1': f'{CORE}/src/config/OTAConfig.h',
              'AWG2': f'{CORE}/src/config/OTAConfig.h',
              'SUP1': 'apps/SUP1/SupVersion.h', 'HMI1': 'apps/HMI1/HmiVersion.h'}

def git(*args):
    return subprocess.check_output(['git', *args], text=True).strip()

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def version(text):
    m = re.search(r'^version=(\d+\.\d+\.\d+)$', text, re.M)
    if not m:
        raise ValueError('missing canonical SueloCore semver')
    return m.group(1)

def semver(v):
    if not re.fullmatch(r'(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)', v):
        raise ValueError(f'invalid core version: {v}')
    return tuple(map(int, v.split('.')))

def check_core(base=None):
    current = version(Path(f'{CORE}/library.properties').read_text())
    semver(current)
    changelog = Path(f'{CORE}/CHANGELOG.md').read_text()
    if not re.search(r'^## '+re.escape(current)+r'(?:\s|$)', changelog, re.M):
        raise ValueError('core changelog missing current version heading')
    if base:
        before = version(git('show', f'{base}:{CORE}/library.properties'))
        changed = git('diff', '--name-only', base, 'HEAD', '--', f'{CORE}/src')
        if semver(current) < semver(before):
            raise ValueError('SueloCore version decreased')
        if changed and semver(current) <= semver(before):
            raise ValueError('SueloCore runtime source changed without version increment')
        if changed and not git('diff', '--name-only', base, 'HEAD', '--', f'{CORE}/CHANGELOG.md'):
            raise ValueError('SueloCore runtime source changed without changelog update')
    print(f'SueloCore {current}: metadata/policy check passed')

def identity(app):
    if app not in IDENTITIES:
        return None, None
    text = Path(IDENTITIES[app]).read_text()
    v = re.search(r'VERSION\[\]\s*=\s*"([A-Za-z0-9._-]+)"', text)
    b = re.search(r'BUILD\s*=\s*(\d+)', text)
    if not v or not b or not 0 < int(b.group(1)) <= 4294967295:
        raise ValueError(f'missing or invalid identity for {app}')
    return v.group(1), int(b.group(1))

def create(app, folder):
    sha = git('rev-parse', 'HEAD')
    if sha != os.environ['GITHUB_SHA']:
        raise ValueError('checkout differs from GitHub SHA')
    if git('status', '--porcelain', '--untracked-files=no'):
        raise ValueError('tracked source changed after checkout')
    v,b = identity(app)
    image = folder/f'{app}.ino.bin'
    if not 0 < image.stat().st_size <= 1966080 or image.read_bytes()[0] != 0xe9:
        raise ValueError('invalid app image')
    data = dict(schema=1, device=app, version=v, build=b, source_commit=sha,
                core_version=version(Path(f'{CORE}/library.properties').read_text()),
                core_tree=git('rev-parse', f'HEAD:{CORE}'),
                repository=os.environ['GITHUB_REPOSITORY'], run_id=os.environ['GITHUB_RUN_ID'],
                run_attempt=os.environ['GITHUB_RUN_ATTEMPT'], ref=os.environ['GITHUB_REF'],
                fqbn=FQBN, image_file=image.name, image_bytes=image.stat().st_size,
                image_sha256=digest(image), compile_log_sha256=digest(folder/'compile.log'),
                toolchain_sha256=digest(folder/'toolchain.txt'))
    if app != 'PMON':
        m = read_manifest(folder/'ota-publish/manifest.txt', app)
        if (m['version'], int(m['build']), int(m['size']), m['sha256']) != (v,b,data['image_bytes'],data['image_sha256']):
            raise ValueError('manifest and compiled identity differ')
        if digest(folder/'ota-publish'/m['file']) != data['image_sha256']:
            raise ValueError('manifest bundle image differs from compiled image')
    (folder/'build-provenance.json').write_text(json.dumps(data, indent=2, sort_keys=True)+'\n', encoding='utf-8')
    print(f'{app}: provenance {sha} / {data["image_sha256"]}')
    return data

def verify(folder, run, app, repository):
    """Bind downloaded artifact to the selected successful main run and manifest."""
    p = json.loads((folder/'build-provenance.json').read_text())
    if (run['conclusion'] != 'success' or run['head_branch'] != 'main'
            or run['head_repository']['full_name'] != repository
            or run['path'] != '.github/workflows/compile.yml'):
        raise ValueError('not an approved main compilation run')
    expected = dict(schema=1, device=app, repository=repository, ref='refs/heads/main',
                    source_commit=run['head_sha'], run_id=str(run['id']), fqbn=FQBN,
                    image_file=f'{app}.ino.bin')
    for k,v in expected.items():
        if p.get(k) != v:
            raise ValueError(f'provenance mismatch: {k}')
    # A successful rerun can retain a successful job artifact from an earlier attempt.
    # Require an explicit valid attempt no later than the selected completed run.
    attempt = p.get('run_attempt','')
    if not isinstance(attempt,str) or not attempt.isdecimal() or not 1 <= int(attempt) <= int(run['run_attempt']):
        raise ValueError('invalid artifact run attempt')
    for field in ('source_commit','core_tree'):
        if not re.fullmatch(r'[0-9a-f]{40}', p[field]):
            raise ValueError(f'invalid Git identity: {field}')
    semver(p['core_version'])
    m = read_manifest(folder/'ota-publish/manifest.txt', app)
    if (p['version'], p['build'], p['image_bytes'],p['image_sha256']) != (m['version'],int(m['build']),int(m['size']),m['sha256']):
        raise ValueError('provenance/manifest mismatch')
    for path,sha in [(folder/p['image_file'],p['image_sha256']),
                     (folder/'ota-publish'/m['file'],p['image_sha256']),
                     (folder/'compile.log',p['compile_log_sha256']),
                     (folder/'toolchain.txt',p['toolchain_sha256'])]:
        if digest(path)!=sha:
            raise ValueError(f'provenance digest mismatch: {path.name}')
    if (folder/p['image_file']).stat().st_size != p['image_bytes']:
        raise ValueError('image size mismatch')
    return p,m

def publish_verified(folder, run, distribution, app, repository):
    from publish_ota import publish
    p,m = verify(folder,run,app,repository)
    dest = distribution/app
    sidecar = dest/(m['file']+'.provenance.json')
    blob = (folder/'build-provenance.json').read_bytes()
    if sidecar.exists() and sidecar.read_bytes() != blob:
        raise ValueError('immutable provenance collision; choose original artifact or new version')
    if (dest/m['file']).exists() and not sidecar.exists():
        raise ValueError('existing legacy binary has no recorded provenance; do not relabel; use a new version')
    publish(folder/'ota-publish',distribution,app)
    if not sidecar.exists():
        sidecar.write_bytes(blob)
    print(f'Verified provenance staged for {app}; no deployment until Git push')

if __name__ == '__main__':
    ap=argparse.ArgumentParser(); sub=ap.add_subparsers(dest='command',required=True)
    c=sub.add_parser('check-core');c.add_argument('--base')
    c=sub.add_parser('create');c.add_argument('device',choices=DEVICES);c.add_argument('folder',type=Path)
    c=sub.add_parser('publish');c.add_argument('device',choices=tuple(IDENTITIES));c.add_argument('folder',type=Path);c.add_argument('run',type=Path);c.add_argument('distribution',type=Path);c.add_argument('repository')
    a=ap.parse_args()
    if a.command=='check-core': check_core(a.base)
    elif a.command=='create':create(a.device,a.folder)
    else:publish_verified(a.folder,json.loads(a.run.read_text()),a.distribution,a.device,a.repository)
