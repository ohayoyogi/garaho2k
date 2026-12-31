#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run a shell command on the KYF31 mainline initramfs over telnet and print its output.

  kyf31_mlsh.py 'uname -a'          # exit status of the command is passed through
  kyf31_mlsh.py -t 300 'long job'   # timeout in seconds (default 60)

The initramfs runs busybox telnetd -l /bin/sh on 172.16.42.1:23 (USB NCM).
"""
import argparse
import re
import shlex
import socket
import sys
import time

HOST = "172.16.42.1"
IAC = 255


def strip_telnet(data: bytes) -> bytes:
    out = bytearray()
    i = 0
    while i < len(data):
        b = data[i]
        if b == IAC and i + 1 < len(data):
            cmd = data[i + 1]
            if cmd in (251, 252, 253, 254) and i + 2 < len(data):  # WILL/WONT/DO/DONT opt
                i += 3
                continue
            if cmd == 250:  # SB ... IAC SE
                end = data.find(bytes([IAC, 240]), i)
                i = len(data) if end < 0 else end + 2
                continue
            i += 2
            continue
        out.append(b)
        i += 1
    return bytes(out)


def transfer(host: str, remote_cmd: str, send: bytes = None, port: int = 9100) -> bytes:
    """Start `remote_cmd` (which runs busybox nc -l -p PORT) in the background on the
    phone, connect to it, send `send` (then close our side) or read until it closes."""
    s = socket.create_connection((host, 23), timeout=10)
    s.sendall(("(%s) </dev/null >/dev/null 2>&1 &\nexit\n" % remote_cmd).encode())
    time.sleep(0.8)
    s.close()
    for _ in range(20):
        try:
            d = socket.create_connection((host, port), timeout=10)
            break
        except OSError:
            time.sleep(0.2)
    else:
        raise SystemExit("kyf31_mlsh: could not connect to port %d" % port)
    data = b""
    if send is not None:
        d.sendall(send)
        d.shutdown(socket.SHUT_WR)
    d.settimeout(30)
    while True:
        chunk = d.recv(1 << 16)
        if not chunk:
            break
        data += chunk
    d.close()
    return data


def main() -> int:
    try:
        return run()
    except ConnectionError as exc:
        print(f"kyf31_mlsh: connection failed before status marker ({exc})", file=sys.stderr)
        return 125


def run() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("-t", "--timeout", type=float, default=60)
    ap.add_argument("--host", default=HOST)
    ap.add_argument("--push", nargs=2, metavar=("LOCAL", "REMOTE"),
                    help="copy a file to the phone instead of running a command")
    ap.add_argument("--pull", nargs=2, metavar=("REMOTE", "LOCAL"),
                    help="copy a file (or a device such as /dev/fb0) from the phone")
    ap.add_argument("cmd", nargs="?")
    a = ap.parse_args()

    if a.push:
        local, remote = a.push
        transfer(a.host, "nc -l -p 9100 > %s" % remote, open(local, "rb").read())
        return 0
    if a.pull:
        remote, local = a.pull
        open(local, "wb").write(transfer(a.host, "nc -l -p 9100 < %s" % remote))
        return 0
    if not a.cmd:
        ap.error("a command is needed")

    marker = "__KYF31_END_%d__" % int(time.time() * 1000)
    s = socket.create_connection((a.host, 23), timeout=10)
    s.settimeout(1)
    time.sleep(0.5)
    # Turn echo off first so the command itself stays out of the output.
    s.sendall(b"stty -echo 2>/dev/null\n")
    time.sleep(0.5)
    try:
        if not s.recv(65536):  # banner and echoed stty
            raise ConnectionError("EOF")
    except socket.timeout:
        pass
    # Keep exit and set -e inside the child so the parent prints the status.
    line = "sh -c %s\necho %s$?\n" % (shlex.quote(a.cmd), marker)
    s.sendall(line.encode())

    buf = b""
    deadline = time.time() + a.timeout
    pat = re.compile((marker + r"(\d+)\r?\n").encode())
    closed = False
    while time.time() < deadline:
        try:
            chunk = s.recv(65536)
        except socket.timeout:
            continue
        if not chunk:
            closed = True
            break
        buf += strip_telnet(chunk)
        # The marker also appears in the echoed command line before stty takes effect;
        # only a marker followed by digits is the real end.
        m = pat.search(buf)
        if m:
            text = buf[: m.start()].decode(errors="replace").replace("\r", "")
            # drop the echoed command line, if echo was still on when it arrived
            lines = text.split("\n")
            lines = [l for l in lines if marker not in l]
            # the shell's prompt can run into the first line of output
            # (busybox ash: "/ # ", or "~ # " when the cwd is $HOME)
            prompt = re.compile(r"^[/~][^ ]* # ?")
            lines = [prompt.sub("", l, count=1) if prompt.match(l) else l for l in lines]
            lines = [l for l in lines if l.strip() not in ("/ #", "~ #")]
            sys.stdout.write("\n".join(lines).strip("\n") + "\n")
            s.close()
            status = int(m.group(1))
            if status:
                print(f"kyf31_mlsh: remote command failed with status {status}", file=sys.stderr)
            return status
    sys.stdout.write(buf.decode(errors="replace").replace("\r", ""))
    s.close()
    if closed:
        raise ConnectionError("EOF")
    sys.stderr.write("kyf31_mlsh: timed out\n")
    return 124


if __name__ == "__main__":
    sys.exit(main())
