#!/bin/sh
set -eu
cd "$(dirname "$0")"
O=../../standalone/out/subdisplay
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude subdisplay.c -o "$O/subdisplay-host"
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude test.c -o "$O/test-host"
"$O/test-host"
"$O/subdisplay-host" --dump "$O/day.png" 1794394800 87 1
"$O/subdisplay-host" --dump "$O/unknown.png" 1794394800 -1 0
"$O/subdisplay-host" --dump "$O/full.png" 1794394800 100 0
python3 - <<'PY'
from pathlib import Path
import struct, zlib
root=Path('../../standalone/out/subdisplay')
for name in ('day','unknown','full'):
 data=(root/(name+'.png')).read_bytes()
 assert data[:8]==b'\x89PNG\r\n\x1a\n'
 pos=8; parts={}
 while pos<len(data):
  n=struct.unpack('>I',data[pos:pos+4])[0];tag=data[pos+4:pos+8];payload=data[pos+8:pos+8+n]
  assert zlib.crc32(tag+payload)==struct.unpack('>I',data[pos+8+n:pos+12+n])[0]
  parts[tag]=payload;pos+=n+12
 assert struct.unpack('>IIBBBBB',parts[b'IHDR'])==(128,36,8,0,0,0,0)
 raw=zlib.decompress(parts[b'IDAT']);assert len(raw)==36*129
 assert set(raw)=={0,255}
 assert all(raw[y*129]==0 for y in range(36))
print('PASS: PNG dimensions, chunk CRC, zlib Adler32, pixels; three battery states')
PY
