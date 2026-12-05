"""Report actual Arduino compiler size and OTA image size; CI credentials must be absent."""
import pathlib, re, sys, json
p=pathlib.Path(sys.argv[1]); app=sys.argv[2]
log=(p/'compile.log').read_text()
m=re.search(r'Sketch uses (\d+) bytes.*?Maximum is (\d+) bytes',log,re.S)
r=re.search(r'Global variables use (\d+) bytes.*?Maximum is (\d+) bytes',log,re.S)
if not m or not r: raise SystemExit('Missing compiler size report')
used,capacity=map(int,m.groups()); ram,ram_max=map(int,r.groups())
if capacity!=1966080: raise SystemExit(f'Unexpected app capacity {capacity}; expected 1966080')
image=p/f'{app}.ino.bin'; image_size=image.stat().st_size
if image_size>capacity: raise SystemExit('OTA image exceeds partition')
report=dict(app=app,program_bytes=used,slot_bytes=capacity,image_bytes=image_size,static_ram_bytes=ram,static_ram_limit=ram_max)
(p/'size-report.json').write_text(json.dumps(report,indent=2)+'\n')
print(f'### {app} — firmware size\n')
print(f'- Program: {used:,} / {capacity:,} bytes ({100*used/capacity:.1f}%)')
print(f'- OTA binary: {image_size:,} bytes; {capacity-image_size:,} bytes slot headroom')
print(f'- Static RAM: {ram:,} / {ram_max:,} bytes ({100*ram/ram_max:.1f}%)')
if max(used,image_size)>0.85*capacity: print('\n**Warning:** application exceeds 85% budget.')
if not (p/f'{app}.ino.map').exists(): print('\nLinker map not exported by toolchain; compiler totals still recorded.')
