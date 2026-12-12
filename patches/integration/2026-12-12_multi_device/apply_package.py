#!/usr/bin/env python3
"""Validate source baseline and apply monitoring-only candidate. No compilation or flashing."""
import hashlib,json,pathlib,subprocess,sys
here=pathlib.Path(__file__).resolve().parent
if len(sys.argv)>2:raise SystemExit('Usage: py apply_package.py [REPOSITORY]')
root=pathlib.Path(sys.argv[1]).resolve() if len(sys.argv)==2 else here.parents[2]/'suelo-firmware'
def git(*args):return subprocess.check_output(['git','-C',str(root),*args],text=True).strip()
def digest(p):return hashlib.sha256(p.read_bytes().replace(b'\r\n',b'\n')).hexdigest() if p.is_file() else None
if pathlib.Path(git('rev-parse','--show-toplevel')).resolve()!=root.resolve():raise SystemExit('Not repository root')
branch=git('branch','--show-current')
if not branch.startswith('feature/'):raise SystemExit('Use the development feature branch, not main')
if git('status','--porcelain'):raise SystemExit('Working tree not clean; no changes made')
for rel,h in json.loads((here/'unchanged-baseline.json').read_text()).items():
 if digest(root/rel)!=h:raise SystemExit('Unchanged baseline mismatch: '+rel+'; no files changed')
m=json.loads((here/'manifest.json').read_text())
original={}
for rel,h in m.items():
 dst=root/rel;src=here/'payload'/rel
 if digest(dst)!=h['before']:raise SystemExit('Baseline mismatch: '+rel+'; no files changed')
 if digest(src)!=h['after']:raise SystemExit('Payload mismatch: '+rel+'; no files changed')
 original[rel]=dst.read_bytes()
written=[]
try:
 for rel in m:
  written.append(rel);(root/rel).write_bytes((here/'payload'/rel).read_bytes())
except Exception:
 for rel in written:(root/rel).write_bytes(original[rel])
 raise
print('Applied',len(m),'files to',branch,'; review git diff before commit')
