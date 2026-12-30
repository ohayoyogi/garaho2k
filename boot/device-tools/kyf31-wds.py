#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Hold one QMI WDS data call on the KYF31's modem: kyf31-wds.py DEV APN
#
# The call lives as long as the WDS client that started it, so this keeps the client open:
# it starts an IPv4 call, prints the settings as "key=value" lines (addr, prefix, gw, dns1,
# dns2), reports "status=..." every 20 s, and stops the call on SIGTERM/SIGINT.
# Raw QMUX on the rpmsg_wwan_ctrl port; no libqmi needed (qmicli drops the call when it exits).
import os, select, signal, socket, struct, sys, time

DEV, APN = sys.argv[1], sys.argv[2]
WDS = 0x01
fd = os.open(DEV, os.O_RDWR)


def tlv(t, v):
    return struct.pack("<BH", t, len(v)) + v


def qmux(svc, cid, sdu):
    return bytes([1]) + struct.pack("<HBBB", len(sdu) + 5, 0, svc, cid) + sdu


def tlvs(b):
    out, i = {}, 0
    while i + 3 <= len(b):
        t, l = struct.unpack_from("<BH", b, i)
        out[t] = b[i + 3:i + 3 + l]
        i += 3 + l
    return out


pending = []


def recv(match, timeout=10):
    end = time.time() + timeout
    while time.time() < end:
        for p in list(pending):
            if match(p):
                pending.remove(p)
                return p
        r, _, _ = select.select([fd], [], [], 0.3)
        if r:
            pending.append(os.read(fd, 65536))
    return None


# CTL: allocate a WDS client
os.write(fd, qmux(0, 0, struct.pack("<BBHH", 0, 1, 0x22, 4) + tlv(1, bytes([WDS]))))
r = recv(lambda p: p[4] == 0 and p[7] == 1)
if r is None:
    sys.exit("no WDS client")
cid = r[-1]
txid = 0


def call(msg, body, timeout=60):
    global txid
    txid += 1
    os.write(fd, qmux(WDS, cid, struct.pack("<BHHH", 0, txid, msg, len(body)) + body))
    t = txid
    r = recv(lambda p: p[4] == WDS and p[6] == 2 and struct.unpack_from("<H", p, 7)[0] == t, timeout)
    if r is None:
        print("error=timeout msg 0x%x" % msg, flush=True)
        return None
    rt = tlvs(r[13:])
    res, err = struct.unpack("<HH", rt[2])
    if res:
        print("error=%d msg 0x%x" % (err, msg), flush=True)
        return None
    return rt


handle = None


def release(*_):
    if handle is not None:
        call(0x21, tlv(1, struct.pack("<I", handle)), timeout=10)   # Stop Network
        print("status=stopped", flush=True)
    os.write(fd, qmux(0, 0, struct.pack("<BBHH", 0, 2, 0x23, 5) + tlv(1, bytes([WDS, cid]))))
    sys.exit(0)


signal.signal(signal.SIGTERM, release)
signal.signal(signal.SIGINT, release)

call(0x4D, tlv(1, bytes([4])))                       # Set Client IP Family Preference: IPv4
rt = call(0x20, tlv(0x14, APN.encode()) + tlv(0x19, bytes([4])), timeout=90)   # Start Network
if rt is None:
    release()
handle = struct.unpack("<I", rt[1])[0]

# Get Runtime Settings: DNS, IP address, gateway and subnet mask
rt = call(0x2D, tlv(0x10, struct.pack("<I", 0x0010 | 0x0100 | 0x0200)))
if rt:
    def ip(k):
        return socket.inet_ntoa(struct.pack(">I", struct.unpack("<I", rt[k])[0])) if k in rt else ""
    mask = struct.unpack("<I", rt[0x21])[0] if 0x21 in rt else 0
    print("addr=%s\nprefix=%d\ngw=%s\ndns1=%s\ndns2=%s" % (ip(0x1E), bin(mask).count("1"), ip(0x20),
                                                         ip(0x15), ip(0x16)), flush=True)
while True:
    st = call(0x22, b"", timeout=10)                  # Get Packet Service Status
    if st:
        s = st[1][0]
        print("status=%s" % {1: "disconnected", 2: "connected", 3: "suspended",
                             4: "authenticating"}.get(s, s), flush=True)
        if s == 1:
            handle = None
            release()
    time.sleep(20)
