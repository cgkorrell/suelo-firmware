"""Release metadata and CI policy; no device-side changes or deployment authority."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from publish_ota import read_manifest

DEVICES = ('AWG1', 'AWG2', 'PMON', 'SUP1', 'HMI1', 'BMON')
FQBN = 'esp32:esp32:esp32:FlashSize=4M,PartitionScheme=min_spiffs,DebugLevel=none'
CORE = 'libraries/SueloCore'
IDENTITIES = {'BMON': 'apps/BMON/BmonVersion.h', 'AWG1': 'apps/AWG1/AwgVersion.h',
              'AWG2': 'apps/AWG1/AwgVersion.h',
              'SUP1': 'apps/SUP1/SupVersion.h', 'HMI1': 'apps/HMI1/HmiVersion.h', 'PMON': 'apps/PMON/PmonVersion.h'}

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
    if app in IDENTITIES:
        m = read_manifest(folder/'ota-publish/manifest.txt', app)
        if (m['version'], int(m['build']), int(m['size']), m['sha256']) != (v,b,data['image_bytes'],data['image_sha256']):
            raise ValueError('manifest and compiled identity differ')
        if digest(folder/'ota-publish'/m['file']) != data['image_sha256']:
            raise ValueError('manifest bundle image differs from compiled image')
    (folder/'build-provenance.json').write_text(json.dumps(data, indent=2, sort_keys=True)+'\n', encoding='utf-8')
    print(f'{app}: provenance {sha} / {data["image_sha256"]}')
    return data

def verify(folder, run, app, repository, *, allow_candidate=False):
    """Bind downloaded artifact to the selected successful compilation and manifest."""
    p = json.loads((folder/'build-provenance.json').read_text())
    if (run['conclusion'] != 'success' or (not allow_candidate and run['head_branch'] != 'main')
            or run['head_repository']['full_name'] != repository
            or run['path'] != '.github/workflows/compile.yml'):
        raise ValueError('not an approved main compilation run')
    expected = dict(schema=1, device=app, repository=repository, ref='refs/heads/'+run['head_branch'],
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

def verify_promotion(folder, run, approved_folder, approved_run, app, repository, approved_sha):
    """Promote exact qualified bytes; main CI is an integration gate, not a rebuild source."""
    for r in (run, approved_run):
        if r.get('event') not in ('push', 'workflow_dispatch'):
            raise ValueError('only branch compilation runs may be promoted')
    p,m = verify(folder,run,app,repository,allow_candidate=True)
    q,_ = verify(approved_folder,approved_run,app,repository)
    if not re.fullmatch(r'[0-9a-fA-F]{64}', approved_sha) or p['image_sha256'] != approved_sha.lower():
        raise ValueError('qualified SHA-256 mismatch')
    for k in ('device','version','build','core_version','core_tree','fqbn','toolchain_sha256'):
        if p[k] != q[k]:
            raise ValueError(f'approved build input mismatch: {k}')
    # Full history is fetched by the publication workflow. Require actual ancestry,
    # not merely a matching tree or a successful PR merge-test run.
    for ancestor,descendant in ((p['source_commit'],q['source_commit']),(q['source_commit'],'HEAD')):
        if subprocess.run(['git','merge-base','--is-ancestor',ancestor,descendant]).returncode:
            raise ValueError('source ancestry check failed')
    # Deliberately conservative: only ordinary Markdown files in docs/ may differ.
    # --no-renames ensures both sides of a rename are checked.
    delta = subprocess.check_output(['git','diff','--raw','--no-renames','-z',
                                    p['source_commit'],q['source_commit']])
    fields = delta.split(b'\x00')
    if fields[-1] != b'' or (len(fields)-1) % 2:
        raise ValueError('unexpected Git diff format')
    for meta,path in zip(fields[0:-1:2],fields[1:-1:2]):
        modes = meta.split()[:2]
        if (not re.fullmatch(rb'docs/[A-Za-z0-9_./-]+\.md',path)
                or any(mode not in (b':100644',b':000000',b'100644',b'000000') for mode in modes)):
            raise ValueError('non-documentation source difference: '+repr(path))
    return p,m

def publish_verified(folder, run, distribution, app, repository, *, approval=None):
    from publish_ota import publish
    if approval is None:
        p,m = verify(folder,run,app,repository)
    else:
        approved_folder,approved_run,approved_sha = approval
        p,m = verify_promotion(folder,run,approved_folder,approved_run,app,repository,approved_sha)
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
    c.add_argument('--approved-folder',type=Path);c.add_argument('--approved-run',type=Path);c.add_argument('--qualified-sha256')
    a=ap.parse_args()
    if a.command=='check-core': check_core(a.base)
    elif a.command=='create':create(a.device,a.folder)
    else:
        options=(a.approved_folder,a.approved_run,a.qualified_sha256)
        if any(options) and not all(options):
            ap.error('promotion requires approved folder, approved run and qualified SHA-256')
        approval=(a.approved_folder,json.loads(a.approved_run.read_text()),a.qualified_sha256) if all(options) else None
        publish_verified(a.folder,json.loads(a.run.read_text()),a.distribution,a.device,a.repository,approval=approval)
