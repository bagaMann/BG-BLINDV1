"""Check the Telink image and wrap the complete BIN in a Zigbee OTA subelement."""
import binascii
import hashlib
from pathlib import Path
import struct
import sys
binfile = Path(sys.argv[1])
b = binfile.read_bytes()
u32 = lambda i: struct.unpack_from('<I', b, i)[0]
assert 0x10000 < len(b) < 0x40000 and len(b) % 16 == 4
assert b[6:12] == b'\x5d\x02KNLT' and u32(24) == len(b)
assert binascii.crc32(b[:-4]) ^ 0xffffffff == u32(len(b)-4)
ver = u32(2)
maker, typ = struct.unpack_from('<HH', b, 18)
assert (maker,typ,ver) == (0x1141,0x036b,0x10023001)
h = struct.pack('<I5HIH32sI',0x0beef11e,0x100,56,0,maker,typ,ver,2,
                b'BG-BLINDV1 ZT3L',len(b)+62)
ota = binfile.with_name(f'{maker:04X}-{typ:04X}-{ver:08X}-BG-BLINDV1.zigbee')
ota.write_bytes(h + struct.pack('<HI',0,len(b)) + b)
assert ota.read_bytes()[62:] == b
with binfile.with_name('SHA256SUMS').open('w') as f:
    for p in sorted([*binfile.parent.glob("BG-BLINDV1_*.bin"), *binfile.parent.glob("*-BG-BLINDV1.zigbee")]):
        print(p.name, p.stat().st_size)
        print(hashlib.sha256(p.read_bytes()).hexdigest(), p.name, sep='  ', file=f)
