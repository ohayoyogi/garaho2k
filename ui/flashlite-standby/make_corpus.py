#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate original, deterministic SWF test content without dependencies."""
import math, os, struct, sys
from swfgen.core import *
from swfgen.avm1 import Assembler, record

def action(a): return tag(12, a.assemble())
def setval(a, name, val): return a.push(name,val).op('set_variable')
def fs(a, name, command, *args):
    # Push arguments last-to-first, then command and count including the command.
    a.push(name, *reversed(args), command, len(args) + 1).op('fscommand2').op('set_variable')
    return a

def anim():
    t=[]
    for i in range(30): t.append(shape(i+1, 9+i%5, (35+i*7, 60+i*5, 180-i*4,255), (0x10 if i%2 else 0x12) if i%3==0 else None, i%4==0))
    t += [edit(100,'counter'),place(100,100,10,12)]
    a=Assembler(); setval(a,'counter',0); t.append(action(a))
    for f in range(60):
        for i in range(30):
            x=115+75*math.sin(f*math.tau/60+i*0.44); y=150+95*math.cos(f*math.tau/60+i*0.33)
            t.append(place(i+1,i+1,x,y) if f==0 else move(i+1,x,y))
        a=Assembler().push('counter','counter').op('get_variable').push(1).op('add').op('set_variable')
        t.extend((action(a),tag(1)))
    return movie(4,15,60,t)

def keys():
    t=[shape(1,10,(180,200,240,255))]
    keys=[(str(i),ord(str(i))) for i in range(10)]+[('*',42),('#',35),('LEFT',1),('RIGHT',2),('UP',14),('DOWN',15),('ENTER',13)]
    for i,(name,key) in enumerate(keys):
        a=Assembler(); setval(a,'key',name)
        t.extend((button(10+i,1,key,a.assemble()),place(10+i,10+i,0,0)))
    caps=['_capSMS','_capMMS','_capStreamSound','_capMIDI','_capSMAF','_capMFi','_capMP3','_capEmail','_capLoadData']
    variables=['key','fullscreen','softkeys','battery','maxbattery','signal','day','hour','language','platform','device','vibrate','quality','version'] + ['display'+v for v in caps]
    for i,v in enumerate(variables):
        # 16 px boxes on a 13 px pitch: a 12 px device font plus its gutters is not clipped.
        t += [edit(100+i,v,235,16,v+":"),place(100+i,100+i,3,i*13)]
    a=Assembler(); setval(a,'key','press a key')
    for var,cmd,args in [('fullscreen','FullScreen',(True,)),('softkeys','SetSoftKeys',('Menu','Back')),('battery','GetBatteryLevel',()),('maxbattery','GetMaxBatteryLevel',()),('signal','GetSignalLevel',()),('day','GetDateDay',()),('hour','GetTimeHours',()),('language_status','GetLanguage',('language',)),('platform_status','GetPlatform',('platform',)),('device_status','GetDevice',('device',)),('vibrate','StartVibrate',(100,0,1)),('stopvibrate','StopVibrate',()),('quality','SetQuality',('low',))]: fs(a,var,cmd,*args)
    a.push('version','$version').op('get_variable').op('set_variable')
    for cap in caps: a.push('display'+cap,cap).op('get_variable').op('set_variable')
    t.extend((action(a),tag(1)))
    return movie(4,15,1,t)

def focus():
    # Three buttons for D-pad focus: the arrows move the focus rectangle, Select presses.
    # '*' on the first button turns the rectangle red through SetFocusRectColor.
    from swfgen.core import click_button
    t=[shape(1,60,(90,150,230,255)),shape(2,60,(240,160,60,255)),edit(10,'status',235,16,'focus test')]
    RELEASE=1<<3
    for i in range(3):
        a=Assembler(); setval(a,'status','pressed %d'%(i+1))
        conds=[(RELEASE,a.assemble())]
        if i==0:
            b=Assembler(); fs(b,'rect','SetFocusRectColor',255,0,0); setval(b,'status','rect red')
            conds.append((42<<9,b.assemble()))
        t.extend((click_button(20+i,1+i%2,conds),place(20+i,20+i,90,40+i*90)))
    t.extend((place(10,10,3,3),tag(1)))
    return movie(4,15,1,t)

def heavy():
    t=[shape(i+1,8+i%7,((i*53)%256,(i*97)%256,(i*37)%256,255),0x10 if i%5==0 else None, i%7==0) for i in range(200)]
    for f in range(60):
        for i in range(200):
            x=(i*37+f*2)%230; y=(i*59+round(15*math.sin(f/8+i)))%310; alpha=80+(i*13)%177
            t.append(place(i+1,i+1,x,y,alpha) if f==0 else move(i+1,x,y,alpha))
        t.append(tag(1))
    return movie(4,15,60,t)

def function2(code):
    # Anonymous, zero arguments, no preloaded registers.
    return record(0x8e,b'\0'+U16(0)+b'\x00'+U16(0)+U16(len(code))) + code

def as2():
    t=[shape(1,8,(50,130,230,255)), bitmap(2),bitmap_shape(3,2),sprite(4,[tag(1)]),place(4,300,name='driver'),place(3,301,90,115,angle=.5)]
    for i in range(50): t.append(place(1,i+1,10+(i%10)*21,30+(i//10)*22,name='o%d'%i))
    for i,v in enumerate(('battery','caps','key')): t.extend((edit(400+i,v,230,20),place(400+i,400+i,5,225+i*23)))
    # Build a function value and attach it to driver.onEnterFrame.
    body=Assembler()
    for i in range(50):
        name='o%d'%i
        body.push('_root').op('get_variable').push(name).op('get_member').push('_x')
        body.push('_root').op('get_variable').push(name).op('get_member').push('_x').op('get_member').push(1).op('add').op('set_member')
    main=Assembler().push('driver').op('get_variable').push('onEnterFrame')
    main.items.append(('raw',function2(body.assemble())))
    main.op('set_member')
    # Listener is the driver sprite; its onKeyDown stores Key.getCode().
    kb=Assembler().push('key',0,'Key').op('get_variable').push('getCode').op('call_method').op('set_variable')
    for code, dx, dy in ((37,-3,0),(38,0,-3),(39,3,0),(40,0,3)):
        kb.push('key').op('get_variable').push(code).op('equals').branch('if','arrow%d'%code)
    kb.branch('jump','done')
    for code,dx,dy in ((37,-3,0),(38,0,-3),(39,3,0),(40,0,3)):
        kb.label('arrow%d'%code)
        axis,delta=('_x',dx) if dx else ('_y',dy)
        kb.push('_root').op('get_variable').push('o0').op('get_member').push(axis)
        kb.push('_root').op('get_variable').push('o0').op('get_member').push(axis).op('get_member').push(delta).op('add').op('set_member').branch('jump','done')
    kb.label('done')
    main.push('driver').op('get_variable').push('onKeyDown'); main.items.append(('raw',function2(kb.assemble()))); main.op('set_member')
    main.push('driver').op('get_variable').push(1,'Key').op('get_variable').push('addListener').op('call_method').op('pop')
    main.push('battery','GetBatteryLevel',1,'fscommand2').op('call_function').op('set_variable')
    main.push('caps','System').op('get_variable').push('capabilities').op('get_member').push('version').op('get_member').op('set_variable')
    t += [action(main),tag(1)]
    return movie(7,15,1,t)

def wallpaper():
    t=[shape(i+1,25,(30+i*15,90+i*10,160+i*5,255),0x12,True) for i in range(10)]
    for i,v in enumerate(('hours','minutes')): t += [edit(100+i,v,100,30),place(100+i,100+i,65+i*55,130)]
    for f in range(60):
        for i in range(10):
            x=(i*31+f)%240; y=(i*47+int(15*math.sin(f/10+i)))%320
            t.append(place(i+1,i+1,x,y) if f==0 else move(i+1,x,y))
        a=Assembler(); fs(a,'hours','GetTimeHours'); fs(a,'minutes','GetTimeMinutes'); t += [action(a),tag(1)]
    return movie(4,15,60,t,(235,245,255))

def device_sounds():
    # Original silent SMF and Handy Phone SMAF files, with valid end markers.
    midi = b'MThd' + struct.pack('>IHHH', 6, 0, 1, 96) + b'MTrk' + struct.pack('>I', 4) + b'\x00\xff\x2f\x00'
    def chunk(name, data): return name + struct.pack('>I', len(data)) + data
    cnti = chunk(b'CNTI', bytes([0, 1, 1, 0, 0]))
    track = chunk(b'MTR\x00', bytes([0, 0, 0, 0, 0, 0]) + chunk(b'Mtsq', bytes(4)))
    body = cnti + track
    header = b'MMMD' + struct.pack('>I', len(body) + 2) + body
    import binascii
    smaf = header + struct.pack('>H', binascii.crc_hqx(header, 0xffff) ^ 0xffff)
    tags = []
    for ident, data in [(1, midi), (2, smaf)]:
        tags.append(tag(14, U16(ident) + b'\xf2' + U32(0) + data))
        tags.append(tag(15, U16(ident) + b'\x00'))
    tags.append(tag(1))
    for ident in (1, 2): tags.append(tag(15, U16(ident) + b'\x20'))
    tags.append(tag(1))
    return movie(4, 15, 2, tags)

def main(out):
    os.makedirs(out,exist_ok=True)
    for name,fn in [('fl11_anim',anim),('fl11_keys',keys),('fl11_heavy',heavy),('fl2_as2',as2),('fl_wallpaper',wallpaper),('fl_device_sound',device_sounds),('fl_focus',focus)]:
        with open(os.path.join(out,name+'.swf'),'wb') as f: f.write(fn())
if __name__=='__main__':
    if len(sys.argv)!=2: sys.exit('Usage: make_corpus.py OUTDIR')
    main(sys.argv[1])
