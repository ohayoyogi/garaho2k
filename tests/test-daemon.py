#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the real daemon and IPC without wake privileges or a display."""
import configparser
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import tempfile
import time

binary = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory(prefix='alarm-daemon-') as directory:
    runtime = Path(directory)
    endpoint = str(runtime / 'alarm.sock')
    env = dict(os.environ, XDG_RUNTIME_DIR=directory, BANANUI_ALARM_SOCKET=endpoint,
               BANANUI_ALARM_PLAYER='exec sleep 60')
    store = str(runtime / 'alarms.ini')

    def start():
        proc = subprocess.Popen([binary, '--no-wake', '--no-ui', '--ring-seconds', '3', '--store', store], env=env)
        for _ in range(300):
            if proc.poll() is not None:
                raise AssertionError('常駐処理が終了しました')
            if Path(endpoint).exists():
                return proc
            time.sleep(.05)
        raise AssertionError('接続先が作成されませんでした')

    def request(command, valid=True):
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as client:
            client.settimeout(3)
            client.connect(endpoint)
            client.sendall(command.encode())
            reply = client.recv(32768).decode()
        if not valid:
            assert reply.startswith('ERROR '), reply
            return
        assert not reply.startswith('ERROR '), reply
        result = configparser.ConfigParser()
        result.read_string(reply)
        return result

    def wait_ring(value, seconds=12):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            state = request('list')
            if state.getboolean('State', 'ringing') == value:
                return state
            time.sleep(.1)
        raise AssertionError('鳴動状態が変わりませんでした')

    proc = start()
    try:
        state = request('set 0 7 30 1 1')
        assert state.getboolean('Alarm 1', 'daily')
        assert state.getint('State', 'next') > int(time.time())
        request('set 0 24 0 0 1', False)
        request('test 0', False)
        request('set 1 8 45 0 0')
        assert request('list').getint('State', 'next') == 0
        request('test 1')
        wait_ring(True)
        assert (runtime / 'keep-awake/bananui-alarm').exists()
        state = request('snooze')
        remaining = state.getint('State', 'snooze') - int(time.time())
        assert 298 <= remaining <= 300
        assert not (runtime / 'keep-awake/bananui-alarm').exists()
        # Snooze and alarm edits survive a daemon restart.
        proc.terminate()
        assert proc.wait(timeout=10) == 0
        proc = start()
        state = request('list')
        assert state.getint('State', 'snooze') > int(time.time())
        assert state.getint('Alarm 1', 'hour') == 8
        request('test 1')
        wait_ring(True)
        request('stop')
        wait_ring(False)
        assert request('list').getint('State', 'snooze') == 0
        # Timeout uses the production code path with a shortened test-only limit.
        request('test 1')
        wait_ring(True)
        wait_ring(False)
        # Exercise actual minute alarms: one-shot consumption and daily rearming.
        target = time.localtime(time.time() + 60)
        request(f'set 0 {target.tm_hour} {target.tm_min} 0 1')
        request(f'set 0 {target.tm_hour} {target.tm_min} 1 1')
        state = wait_ring(True, seconds=75)
        assert not state.getboolean('Alarm 2', 'enabled')
        assert state.getboolean('Alarm 3', 'enabled')
        assert state.getint('Alarm 3', 'next') > int(time.time()) + 3600
        request('stop')
        request('delete 2')
        request('delete 3')
        request('delete 1')
        assert not request('list').has_section('Alarm 1')
        # A second daemon must leave the first one's socket intact.
        duplicate = subprocess.run([binary, '--no-wake', '--no-ui', '--store', store], env=env, timeout=15)
        assert duplicate.returncode != 0
        request('list')
    finally:
        proc.send_signal(signal.SIGTERM)
        proc.wait(timeout=10)
    assert not Path(endpoint).exists()
    assert not (runtime / 'keep-awake/bananui-alarm').exists()
print('常駐処理の保存・予約・停止・スヌーズ・自動停止・多重起動防止: 成功')
