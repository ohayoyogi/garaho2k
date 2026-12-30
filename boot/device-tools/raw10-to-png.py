# SPDX-License-Identifier: MIT
import struct, zlib, sys
src, dst = sys.argv[1], sys.argv[2]
idx = int(sys.argv[3]) if len(sys.argv) > 3 else 0
W,H,BPL=1632,1224,2040
raw=open(src,'rb').read()
fr=raw[idx*BPL*H:(idx+1)*BPL*H]
last=max((y for y in range(H) if any(fr[y*BPL:y*BPL+BPL])), default=-1)
def row(y):
    line=fr[y*BPL:y*BPL+W*5//4]; px=[]
    for i in range(0,len(line),5):
        b=line[i:i+5]; lo=b[4]
        for k in range(4): px.append((b[k]<<2)|((lo>>(2*k))&3))
    return px
rows=[(row(y),row(y+1)) for y in range(0,H,2)]
vals=[v for r0,r1 in rows[::8] for v in r0[::16]]
vals.sort(); lo=vals[len(vals)//100]; hi=max(lo+16, vals[len(vals)*99//100])
out=bytearray()
for r0,r1 in rows:
    out+=b'\0'
    for x in range(0,W,2):
        B=r0[x]; G=(r0[x+1]+r1[x])//2; R=r1[x+1]
        out+=bytes(max(0,min(255,(v-lo)*255//(hi-lo))) for v in (R,G,B))
def chunk(t,d): return struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d)&0xffffffff)
open(dst,'wb').write(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',W//2,H//2,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(bytes(out),6))+chunk(b'IEND',b''))
print("last nonzero row", last, "levels p1..p99", lo, hi)
