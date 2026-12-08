#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

alarmd, fake = map(lambda p: str(Path(p).resolve()), sys.argv[1:])
with tempfile.TemporaryDirectory(prefix='alarm-feedback-') as tmp:
    root = Path(tmp)
    endpoint = root / 'alarm.sock'
    log = root / 'feedback.log'
    errors = open(root / 'errors', 'w+')
    proc_root = root / 'proc'
    proc_root.mkdir()
    address = None
    bus_number = 0
    env = dict(os.environ, XDG_RUNTIME_DIR=tmp, BANANUI_ALARM_SOCKET=str(endpoint),
               BANANUI_ALARM_PLAYER='exec sleep 60', BANANUI_ALARM_TEST_PROC=str(proc_root))
    env.pop('DBUS_SESSION_BUS_ADDRESS', None)
    processes = []
    def spawn(args, **kwargs):
        proc = subprocess.Popen(args, env=env, **kwargs)
        processes.append(proc)
        return proc
    def bus_start():
        global address, bus_number
        bus_number += 1
        bus_path = root / ('bus' + str(bus_number))
        address = 'unix:path=' + str(bus_path)
        shell = proc_root / '123'
        shell.mkdir(exist_ok=True)
        exe = shell / 'exe'
        if not exe.is_symlink(): exe.symlink_to('/usr/local/libexec/bananui-shell')
        (shell / 'environ').write_bytes(('DBUS_SESSION_BUS_ADDRESS=' + address + '\0').encode())
        env['DBUS_SESSION_BUS_ADDRESS'] = address
        bus = spawn(['dbus-daemon', '--session', '--nofork', '--address=' + address], stderr=errors)
        wait(bus_path.exists)
        service = spawn([fake, str(log)], stdout=subprocess.PIPE, stderr=errors, text=True)
        assert service.stdout.readline().strip() == 'ready'
        return bus, service
    def wait(predicate, timeout=8):
        until = time.monotonic() + timeout
        while time.monotonic() < until:
            if predicate(): return
            time.sleep(.03)
        raise AssertionError('タイムアウト')
    def request(cmd):
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as sock:
            sock.settimeout(2)
            sock.connect(str(endpoint))
            sock.sendall(cmd.encode())
            return sock.recv(32768).decode()
    def lines():
        return log.read_text().splitlines() if log.exists() else []
    try:
        daemon = spawn([alarmd, '--no-wake', '--no-ui', '--ring-seconds', '4', '--store', str(root / 'store')], stderr=errors)
        wait(endpoint.exists)
        # No bus: fallback must start, and the IPC loop remains responsive.
        request('test 1')
        def fallback_seen():
            errors.flush()
            return '振動デバイスが見つかりません' in (root / 'errors').read_text()
        wait(fallback_seen, 4)
        assert 'ringing=true' in request('list').lower()
        request('stop')
        bus, service = bus_start()
        request('test 1')
        wait(lambda: len(lines()) >= 1)
        assert lines()[0] == 'trigger org.bananui.Clock alarm-clock-elapsed 0'
        time.sleep(.3)
        request('snooze')
        wait(lambda: len(lines()) >= 2)
        assert lines()[1] == 'end 42'
        # Kill the first session while ringing; a later ring uses the new bus.
        request('test 1')
        wait(lambda: len(lines()) >= 3)
        bus.terminate(); bus.wait(timeout=5)
        service.wait(timeout=5)
        def fallback_after_disconnect():
            errors.flush()
            return (root / 'errors').read_text().count('振動デバイスが見つかりません') >= 2
        wait(fallback_after_disconnect)
        request('stop')
        bus, service = bus_start()
        request('test 1')
        wait(lambda: len(lines()) >= 4)
        time.sleep(.3)
        request('stop')
        wait(lambda: len(lines()) >= 5)
        assert lines()[-2:] == ['trigger org.bananui.Clock alarm-clock-elapsed 0', 'end 42']
        request('test 1')
        wait(lambda: len(lines()) >= 6)
        wait(lambda: len(lines()) >= 7, 10)
        assert lines()[-2:] == ['trigger org.bananui.Clock alarm-clock-elapsed 0', 'end 42']
    finally:
        for proc in reversed(processes):
            if proc.poll() is None: proc.terminate()
        for proc in reversed(processes):
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        errors.close()
