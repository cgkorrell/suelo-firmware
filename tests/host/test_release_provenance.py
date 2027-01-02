"""Host regression checks for metadata, immutable release and PR version policy."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'tools'))
import release_provenance as rp

class ReleaseTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.old=Path.cwd(); os.chdir(self.tmp.name); self.addCleanup(os.chdir,self.old)
        self.root=Path.cwd()
        self.core=Path(rp.CORE); (self.core/'src').mkdir(parents=True)
        (self.core/'library.properties').write_text('name=SueloCore\nversion=0.6.0\n')
        (self.core/'CHANGELOG.md').write_text('# Changelog\n## 0.6.0\n')
        (self.core/'src/service.cpp').write_text('int x=1;\n')
        h=Path(rp.IDENTITIES['HMI1']);h.parent.mkdir(parents=True);h.write_text('constexpr char VERSION[]="0.1.0";\nconstexpr unsigned BUILD=10001;\n')
        subprocess.run(['git','init','-q'],check=True);self.commit();self.base=rp.git('rev-parse','HEAD')
    def commit(self):
        subprocess.run(['git','add','.'],check=True)
        subprocess.run(['git','-c','user.name=Test','-c','user.email=test@example.invalid','commit','-qm','test'],check=True)
    def bundle(self):
        folder=Path('build/HMI1');(folder/'ota-publish').mkdir(parents=True)
        data=b'\xe9test'; sha=hashlib.sha256(data).hexdigest()
        (folder/'HMI1.ino.bin').write_bytes(data);(folder/'ota-publish/HMI1_0.1.0.bin').write_bytes(data)
        (folder/'compile.log').write_text('test compiler log');(folder/'toolchain.txt').write_text('test inventory')
        (folder/'ota-publish/manifest.txt').write_text(f'schema=1\ntarget=HMI1\nversion=0.1.0\nbuild=10001\nfile=HMI1_0.1.0.bin\nsize={len(data)}\nsha256={sha}\n')
        with patch.dict(os.environ,dict(GITHUB_SHA=self.base,GITHUB_REPOSITORY='test/repo',GITHUB_RUN_ID='7',GITHUB_RUN_ATTEMPT='1',GITHUB_REF='refs/heads/main')):
            rp.create('HMI1',folder)
        run=dict(conclusion='success',head_branch='main',head_repository={'full_name':'test/repo'},path='.github/workflows/compile.yml',head_sha=self.base,id=7,run_attempt=1)
        return folder,run
    def test_core_policy(self):
        rp.check_core(self.base)
        (self.core/'src/service.cpp').write_text('int x=2;\n');self.commit()
        with self.assertRaisesRegex(ValueError,'version increment'): rp.check_core(self.base)
        (self.core/'library.properties').write_text('name=SueloCore\nversion=0.6.1\n');self.commit()
        with self.assertRaisesRegex(ValueError,'changelog'): rp.check_core(self.base)
        (self.core/'CHANGELOG.md').write_text('# Changelog\n## 0.6.1\nFix\n## 0.6.0\n');self.commit();rp.check_core(self.base)
    def test_provenance_and_publication(self):
        folder,run=self.bundle();dist=Path('dist');dist.mkdir()
        p,m=rp.verify(folder,run,'HMI1','test/repo');self.assertEqual(p['core_version'],'0.6.0')
        rp.publish_verified(folder,run,dist,'HMI1','test/repo');rp.publish_verified(folder,run,dist,'HMI1','test/repo')
        side=dist/'HMI1'/(m['file']+'.provenance.json');self.assertTrue(side.exists())
        side.write_text('{}')
        with self.assertRaisesRegex(ValueError,'collision'): rp.publish_verified(folder,run,dist,'HMI1','test/repo')
        side.unlink()
        with self.assertRaisesRegex(ValueError,'legacy binary'): rp.publish_verified(folder,run,dist,'HMI1','test/repo')
    def test_reject_wrong_run_and_corruption(self):
        folder,run=self.bundle()
        for delta in [dict(id=9),dict(head_sha='f'*40),dict(head_branch='feature'),dict(conclusion='failure')]:
            with self.assertRaises(ValueError):rp.verify(folder,{**run,**delta},'HMI1','test/repo')
        (folder/'ota-publish/HMI1_0.1.0.bin').write_bytes(b'\xe9bad')
        with self.assertRaisesRegex(ValueError,'digest mismatch'):rp.verify(folder,run,'HMI1','test/repo')
    def test_immutable_promotion(self):
        folder,run=self.bundle()
        run.update(head_branch='feature/test',event='push')
        pfile=folder/'build-provenance.json'
        p=json.loads(pfile.read_text());p['ref']='refs/heads/feature/test'
        pfile.write_text(json.dumps(p))
        import shutil
        approved=Path('approved');shutil.copytree(folder,approved)
        # Commit only documentation, not generated artifacts.
        docs=Path('docs');docs.mkdir();(docs/'qualification.md').write_text('PASS')
        subprocess.run(['git','add','docs'],check=True)
        subprocess.run(['git','-c','user.name=Test','-c','user.email=test@example.invalid','commit','-qm','docs'],check=True)
        main_sha=rp.git('rev-parse','HEAD')
        q={**p,'ref':'refs/heads/main','source_commit':main_sha,'run_id':'8'}
        (approved/'build-provenance.json').write_text(json.dumps(q))
        main_run={**run,'head_branch':'main','head_sha':main_sha,'id':8}
        args=(folder,run,approved,main_run,'HMI1','test/repo',p['image_sha256'])
        self.assertEqual(rp.verify_promotion(*args)[0],p)
        dist=Path('dist');dist.mkdir()
        rp.publish_verified(folder,run,dist,'HMI1','test/repo',approval=(approved,main_run,p['image_sha256']))
        self.assertEqual((dist/'HMI1/HMI1_0.1.0.bin').read_bytes(),(folder/'HMI1.ino.bin').read_bytes())
        with self.assertRaisesRegex(ValueError,'qualified SHA'):
            rp.verify_promotion(*args[:-1],'0'*64)
        with self.assertRaises(ValueError):
            rp.verify_promotion(folder,{**run,'event':'pull_request'},*args[2:])
        with self.assertRaises(ValueError):
            rp.verify(folder,run,'HMI1','test/repo')
        q['toolchain_sha256']='0'*64
        (approved/'build-provenance.json').write_text(json.dumps(q))
        with self.assertRaises(ValueError): rp.verify_promotion(*args)
        q['toolchain_sha256']=p['toolchain_sha256']
        (approved/'build-provenance.json').write_text(json.dumps(q))
        h=Path(rp.IDENTITIES['HMI1']);h.write_text(h.read_text()+'// changed source')
        subprocess.run(['git','add',str(h)],check=True)
        subprocess.run(['git','-c','user.name=Test','-c','user.email=test@example.invalid','commit','-qm','source'],check=True)
        changed=rp.git('rev-parse','HEAD')
        q['source_commit']=changed
        (approved/'build-provenance.json').write_text(json.dumps(q))
        with self.assertRaisesRegex(ValueError,'non-documentation'):
            rp.verify_promotion(folder,run,approved,{**main_run,'head_sha':changed},'HMI1','test/repo',p['image_sha256'])

    def test_shared_awg_identity(self):
        self.assertEqual(rp.IDENTITIES['AWG1'],rp.IDENTITIES['AWG2'])
        h=Path(rp.IDENTITIES['AWG1']);h.parent.mkdir(parents=True)
        h.write_text('constexpr char VERSION[]="0.8.13";\nconstexpr uint32_t BUILD=81301;\n')
        self.assertEqual(rp.identity('AWG1'),('0.8.13',81301))
        self.assertEqual(rp.identity('AWG1'),rp.identity('AWG2'))

    def test_pmon_identity(self):
        self.assertEqual(rp.IDENTITIES['PMON'],'apps/PMON/PmonVersion.h')
        h=Path(rp.IDENTITIES['PMON']);h.parent.mkdir(parents=True)
        h.write_text('constexpr char VERSION[]="0.1.0";\nconstexpr unsigned BUILD=1001;\n')
        self.assertEqual(rp.identity('PMON'),('0.1.0',1001))
    def test_invalid_version(self):
        for v in ['0.06.0','v0.6.0','0.6','0.6.0-rc1']:
            with self.assertRaises(ValueError):rp.semver(v)

if __name__=='__main__':unittest.main()
