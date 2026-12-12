from pathlib import Path
import sys, hashlib, hmac
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'tools'))
from sup_health_sim import reply
key=bytes(range(32)); boot='b'*32; challenge='a'*32
q=f'SUPH1 Q AWG2 {challenge}'.encode()
r=reply(q,'AWG2',key,boot,123,'OK'); body,tag=r.rsplit(b' ',1)
assert body==f'SUPH1 R AWG2 {challenge} {boot} 123 OK'.encode()
assert hmac.compare_digest(tag,hmac.new(key,body,hashlib.sha256).hexdigest().encode())
assert reply(q,'AWG1',key,boot,123,'OK') is None
assert reply(q+b' ','AWG2',key,boot,123,'OK') is None
assert reply(q[:-1],'AWG2',key,boot,123,'OK') is None
assert reply(q,'AWG2',key,boot,123,'BUSY') != r
assert reply(q,'AWG2',key,'c'*32,123,'OK') != r
print('PASS heartbeat simulator protocol, HMAC and malformed query rejection')
