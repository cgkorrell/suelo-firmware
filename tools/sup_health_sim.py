#!/usr/bin/env python3
"""Authenticated SUP1 bench heartbeat emulator. Not an AWG control service.
Run on a trusted LAN with real AWG EN wires disconnected for watchdog tests.
No key is committed; prompt hides input. Restart process to simulate new boot ID.
"""
import argparse, getpass, hashlib, hmac, re, secrets, socket, time

def reply(packet: bytes, device: str, key: bytes, boot: str, uptime: int, state: str) -> bytes | None:
    m = re.fullmatch(rb'SUPH1 Q (AWG[12]) ([0-9a-f]{32})', packet)
    if not m or m[1].decode() != device:
        return None
    body = f'SUPH1 R {device} {m[2].decode()} {boot} {uptime} {state}'.encode('ascii')
    return body + b' ' + hmac.new(key, body, hashlib.sha256).hexdigest().encode('ascii')

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--device', choices=['AWG1', 'AWG2'], default='AWG2')
    p.add_argument('--bind', default='0.0.0.0')
    p.add_argument('--state', choices=['OK', 'BUSY', 'RESTART_SAFE'], default='OK')
    p.add_argument('--sup-ip', required=True, help='Only answer SUP1 at this source IPv4 address')
    a = p.parse_args()
    raw = getpass.getpass('32-byte shared key (64 lowercase hex characters): ')
    if not re.fullmatch('[0-9a-f]{64}', raw): p.error('Invalid key')
    key = bytes.fromhex(raw)
    boot = secrets.token_hex(16)
    started = time.monotonic()
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind((a.bind, 42100))
        print(f'{a.device} simulator ready UDP 42100 boot={boot} state={a.state}; Ctrl+C to stop', flush=True)
        while True:
            data, peer = sock.recvfrom(256)
            if peer != (a.sup_ip, 42101): continue
            out = reply(data, a.device, key, boot, int(time.monotonic()-started), a.state)
            if out:
                sock.sendto(out, peer)
                print(f'Answered {a.device} challenge from {peer[0]}', flush=True)
if __name__ == '__main__':
    try: main()
    except KeyboardInterrupt: pass
