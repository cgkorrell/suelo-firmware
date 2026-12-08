from pathlib import Path
import tempfile, hashlib, sys
sys.path.insert(0,'tools')
from publish_ota import publish
with tempfile.TemporaryDirectory() as t:
    p=Path(t);s=p/'src';d=p/'dst';s.mkdir();d.mkdir();b=b'\xe9test'
    def bundle(build,version,content=b):
        name='AWG1_'+version+'.bin';(s/name).write_bytes(content)
        (s/'manifest.txt').write_text(f'schema=1\ntarget=AWG1\nversion={version}\nbuild={build}\nfile={name}\nsize={len(content)}\nsha256={hashlib.sha256(content).hexdigest()}\n')
    def reject():
        try:publish(s,d,'AWG1')
        except ValueError:return
        raise AssertionError('invalid publication accepted')
    bundle(30410,'0.3.0-rc4c');publish(s,d,'AWG1');publish(s,d,'AWG1')
    bundle(30411,'0.3.0-rc4c-test');publish(s,d,'AWG1');assert len(list((d/'AWG1').glob('*.bin')))==2
    bundle(30410,'old');reject()
    bundle(30411,'changed');reject()
    bundle(30412,'0.3.0-rc4c-test',b'\xe9changed');reject()
    bundle(30412,'corrupt');(s/'AWG1_corrupt.bin').write_bytes(b'bad');reject()
    print('PASS publisher: valid, repeat, newer, downgrade, changed equal build, filename collision, corruption')
