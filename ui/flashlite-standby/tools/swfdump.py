#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Inspect FWS/CWS SWFs and recursively list sprite tags and actions."""
import os, struct, sys, zlib
sys.path.insert(0,os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from swfgen.avm1 import disassemble
NAMES={0:'End',1:'ShowFrame',2:'DefineShape',9:'SetBackgroundColor',12:'DoAction',14:'DefineSound',15:'StartSound',18:'SoundStreamHead',19:'SoundStreamBlock',26:'PlaceObject2',32:'DefineShape3',34:'DefineButton2',36:'DefineBitsLossless2',37:'DefineEditText',39:'DefineSprite',45:'SoundStreamHead2',56:'ExportAssets'}
def parse(data):
    if len(data)<8 or data[:3] not in (b'FWS',b'CWS'): raise ValueError('not FWS or CWS')
    version=data[3]; length=struct.unpack_from('<I',data,4)[0]
    body=zlib.decompress(data[8:]) if data[:3]==b'CWS' else data[8:]
    if len(body)+8 != length: raise ValueError('file length mismatch')
    if not body: raise ValueError('missing RECT')
    n=body[0]>>3; rectlen=(5+4*n+7)//8
    if len(body)<rectlen+4: raise ValueError('truncated header')
    fps,frames=struct.unpack_from('<HH',body,rectlen)
    def tags(data):
        p=0; result=[]
        while p<len(data):
            if p+2>len(data): raise ValueError('truncated tag header')
            h=struct.unpack_from('<H',data,p)[0]; p+=2; code=h>>6; size=h&63
            if size==63:
                if p+4>len(data): raise ValueError('truncated long tag')
                size=struct.unpack_from('<I',data,p)[0]; p+=4
            if p+size>len(data): raise ValueError('truncated tag body')
            payload=data[p:p+size]; p+=size
            if code==12: disassemble(payload)
            if code==39:
                if size<4: raise ValueError('short sprite')
                children=tags(payload[4:]); expected=struct.unpack_from('<H',payload,2)[0]
                if sum(c==1 for c,_ in children)!=expected: raise ValueError('sprite frame count mismatch')
            result.append((code,payload))
            if code==0:
                if size or p!=len(data): raise ValueError('invalid End or trailing bytes')
                return result
        raise ValueError('missing End')
    result=tags(body[rectlen+4:])
    if sum(c==1 for c,_ in result)!=frames: raise ValueError('frame count mismatch')
    return version,length,fps/256,frames,result

def dump(path):
    with open(path,'rb') as f: data=f.read()
    version,length,fps,frames,tags=parse(data)
    print('SWF version=%d length=%d fps=%g frames=%d' % (version,length,fps,frames))
    def show(tags,indent=''):
        for code,payload in tags:
            print('%s%s (%d) size=%d' % (indent,NAMES.get(code,'Tag'),code,len(payload)))
            if code==12:
                for line in disassemble(payload): print(indent+'  '+line)
            if code==39: show(parse_sprite(payload),indent+'  ')
    show(tags)

def parse_sprite(payload):
    data=payload[4:]; out=[]; p=0
    while p<len(data):
        h=struct.unpack_from('<H',data,p)[0]; p+=2; n=h&63
        if n==63: n=struct.unpack_from('<I',data,p)[0]; p+=4
        out.append((h>>6,data[p:p+n])); p+=n
    return out
if __name__=='__main__':
    if len(sys.argv)!=2: sys.exit('Usage: swfdump.py FILE')
    dump(sys.argv[1])
