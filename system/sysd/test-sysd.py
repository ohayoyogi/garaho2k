#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
import contextlib
import errno
import os
from pathlib import Path
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import time
import unittest

DAEMON = sys.argv.pop(1)


class Sysd(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="sysd-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        for path in ("run/bananui-sys", "run/wpa_supplicant", "etc/default", "etc/bananui",
                     "sys/power", "dev", "proc"):
            (self.root / path).mkdir(parents=True)
        for path in ("sys/power/wake_lock", "sys/power/wake_unlock", "dev/rfkill"):
            (self.root / path).touch()
        self.control = self.root / "run/bananui-sys/control"
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as probe:
            try:
                probe.bind(str(self.root / "probe"))
            except OSError as error:
                if error.errno in (errno.EPERM, errno.EACCES):
                    self.skipTest("Unix socket bind is denied")
                raise

    def put(self, path, data):
        file = self.root / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data)
        return file

    def start(self, uid=None):
        proc = subprocess.Popen([DAEMON, "--root", str(self.root),
                                 "--uid", str(os.geteuid() if uid is None else uid)])
        self.addCleanup(self.stop, proc)
        for _ in range(100):
            self.assertIsNone(proc.poll())
            if self.control.exists() and stat.S_IMODE(self.control.stat().st_mode) == 0o660:
                # A successful connect also waits for listen(), after bind and chmod.
                try:
                    with self.connect():
                        return proc
                except ConnectionRefusedError:
                    pass
            time.sleep(0.01)
        self.fail("control socket did not start")

    def stop(self, proc):
        if proc.poll() is None:
            proc.terminate()
        self.assertEqual(proc.wait(timeout=2), 0)

    def connect(self):
        conn = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        conn.settimeout(2)
        try:
            conn.connect(str(self.control))
        except BaseException:
            conn.close()
            raise
        return conn

    def request(self, conn, request, reply=b"ok"):
        conn.sendall(request)
        self.assertEqual(conn.recv(1024), reply)

    def wait_file(self, path, value):
        for _ in range(100):
            if path.read_bytes() == value:
                return
            time.sleep(0.01)
        self.assertEqual(path.read_bytes(), value)

    def test_sms_wake_lock(self):
        self.start()
        acquire = self.root / "sys/power/wake_lock"
        release = self.root / "sys/power/wake_unlock"
        with self.connect() as client:
            self.request(client, b"wakelock sms on")
            self.assertEqual(acquire.read_bytes(), b"bananui-sms 30000000000")
            # Startup released all locks before the first reply; a regular file
            # (unlike sysfs) keeps the longer names' tails, so empty it now.
            release.write_bytes(b"")
            self.request(client, b"wakelock sms off")
            self.assertEqual(release.read_bytes(), b"bananui-sms")
            release.write_bytes(b"")
            self.request(client, b"wakelock sms on")
        self.wait_file(release, b"bananui-sms")

    def test_sms_wake_lock_expires(self):
        self.start()
        release = self.root / "sys/power/wake_unlock"
        with self.connect() as client:
            release.write_bytes(b"")
            self.request(client, b"wakelock sms on")
            start = time.monotonic()
            while release.read_bytes() != b"bananui-sms" and time.monotonic() - start < 33:
                time.sleep(0.05)
            self.assertGreaterEqual(time.monotonic() - start, 29)
            self.assertEqual(release.read_bytes(), b"bananui-sms")

    def test_record_lock(self):
        self.start()
        acquire = self.root / "sys/power/wake_lock"
        release = self.root / "sys/power/wake_unlock"
        with self.connect() as record:
            self.request(record, b"wakelock record on")
            self.assertEqual(acquire.read_bytes(), b"bananui-record")
            release.write_bytes(b"")
            self.request(record, b"wakelock record off")
            self.assertEqual(release.read_bytes(), b"bananui-record")
            release.write_bytes(b"")
            self.request(record, b"wakelock record on")
        self.wait_file(release, b"bananui-record")

    def test_wake_locks_and_disconnect(self):
        proc = self.start()
        acquire = self.root / "sys/power/wake_lock"
        release = self.root / "sys/power/wake_unlock"
        with self.connect() as a, self.connect() as b:
            self.request(a, b"wakelock call on")
            self.assertEqual(acquire.read_bytes(), b"bananui-call")
            self.request(b, b"wakelock call on")
            release.write_bytes(b"")
            a.close()
            self.request(b, b"wifi-status", b"error wifi-unavailable")
            self.assertEqual(release.read_bytes(), b"")
            b.close()
            self.wait_file(release, b"bananui-call")
        with self.connect() as c:
            self.request(c, b"wakelock low-battery on")
            release.write_bytes(b"")
            self.request(c, b"wakelock feedback 35")
            self.wait_file(release, b"feedbackd-vibra")
            release.write_bytes(b"")
            self.request(c, b"wakelock low-battery off")
            self.assertEqual(release.read_bytes(), b"bananui-low-battery")
            self.request(c, b"wakelock low-battery on")
            release.unlink()
            os.mkfifo(release)
            reader = os.open(release, os.O_RDONLY | os.O_NONBLOCK)
            try:
                self.stop(proc)
                self.assertEqual(os.read(reader, 1024),
                                 b"bananui-callbananui-low-batteryfeedbackd-vibrabananui-smsbananui-record")
            finally:
                os.close(reader)
            self.assertEqual(c.recv(1024), b"")

    def test_peer_uid(self):
        if os.geteuid() == 0:
            self.skipTest("root is always authorized")
        self.start(os.geteuid() + 1)
        with self.connect() as conn:
            self.assertEqual(conn.recv(1024), b"error denied")

    def test_invalid_packets(self):
        self.start()
        with self.connect() as conn:
            for request in (b"wakelock", b"wakelock call", b" on", b"wakelock call on ",
                            b"wakelock feedback 0", b"wakelock feedback +1",
                            b"wakelock feedback 60001", b"wakelock feedback 9" * 4,
                            b"wifi-status wlan0", b"wifi-unknown", b"airplane 2", b"touchpad 1\n",
                            b"led-grant ", b"apn bad\x00apn", b"apn good\nOTHER=bad",
                            b"apn bad\r", b"apn bad apn", b"apn " + b"x" * 101,
                            b"apn \xc3\xb1", b"apn"):
                with self.subTest(request=request):
                    self.request(conn, request, b"error invalid")
            self.request(conn, b"apn " + b"x" * 252, b"error invalid")
            self.request(conn, b"apn " + b"x" * 253, b"error too-long")
            self.request(conn, b"apn valid")
            self.assertEqual(conn.send(b""), 0)
            self.assertEqual(conn.recv(1024), b"error invalid")

    def test_apn_and_symlinks(self):
        original = (b"\n# comment\r\nBANANUI_OTHER=/usr/libexec/other\n"
                    b"BANANUI_DEFAULT_APN_EXTRA=keep\n"
                    b"  export BANANUI_DEFAULT_APN='old.example' # comment\r\n"
                    b"\nBANANUI_DEFAULT_APN=last.example\nLAST=value")
        defaults = self.put("etc/default/bananui-modem", original)
        defaults.chmod(0o640)
        # A writable directory must keep refusing a pre-existing temporary name.
        defaults.parent.chmod(0o775)
        before = defaults.stat()
        sentinel = self.put("sentinel", b"unchanged")
        temporary = defaults.with_suffix(".tmp")
        temporary.symlink_to(sentinel)
        flag = self.root / "etc/bananui/touchpad-off"
        flag.symlink_to(sentinel)
        self.start()
        with self.connect() as conn:
            self.request(conn, b"apn changed", b"error apn-save")
            self.assertTrue(temporary.is_symlink())
            self.assertEqual(defaults.read_bytes(), original)
            temporary.unlink()
            self.request(conn, b"apn apn-1.example")
            expected = original.replace(b"'old.example'", b"apn-1.example")
            expected = expected.replace(b"last.example", b"apn-1.example")
            self.assertEqual(defaults.read_bytes(), expected)
            after = defaults.stat()
            self.assertNotEqual(before.st_ino, after.st_ino)
            self.assertEqual((before.st_mode, before.st_uid, before.st_gid),
                             (after.st_mode, after.st_uid, after.st_gid))
            self.request(conn, b"apn ")
            self.assertEqual(defaults.read_bytes(), expected.replace(b"apn-1.example", b""))
            self.request(conn, b"touchpad 1", b"error touchpad-flag")
            self.request(conn, b"touchpad 0", b"error touchpad-flag")
            self.assertTrue(flag.is_symlink())
            self.assertEqual(sentinel.read_bytes(), b"unchanged")

    def test_rfkill_dhcp_touchpad_and_led(self):
        wlan = self.put("sys/class/rfkill/rfkill0/soft", b"0")
        bt = self.put("sys/class/rfkill/rfkill1/soft", b"0")
        other = self.put("sys/class/rfkill/rfkill2/soft", b"0")
        for i, kind in enumerate((b"wlan", b"bluetooth", b"wwan")):
            self.put(f"sys/class/rfkill/rfkill{i}/type", kind + b"\n")
        self.put("proc/123/comm", b"udhcpc\n")
        self.put("proc/123/status", b"Name:\tudhcpc\nUid:\t0\t0\t0\t0\n")
        self.put("sys/class/input/event0/dev", b"13:64\n")
        self.put("run/udev/data/c13:64", b"E:ID_INPUT_TOUCHPAD=1\n")
        event = self.put("sys/class/input/event0/uevent", b"")
        led = self.put("sys/class/leds/rgb:indicator/delay_on", b"0")
        led.chmod(0o644)
        self.start()
        with self.connect() as a, self.connect() as b:
            self.request(a, b"airplane 1")
            self.assertEqual((self.root / "dev/rfkill").read_bytes(),
                             struct.pack("=IBBBBIBBBB",
                                         0, 1, 3, 1, 0, 0, 2, 3, 1, 0))
            self.assertEqual([p.read_bytes() for p in (wlan, bt, other)], [b"1", b"1", b"0"])
            a.sendall(b"airplane 0")
            self.wait_file(wlan, b"0")
            self.request(b, b"airplane 1")
            self.assertEqual(a.recv(1024), b"error cancelled")
            a.sendall(b"airplane 0")
            self.request(b, b"touchpad 1")
            self.assertTrue((self.root / "etc/bananui/touchpad-off").exists())
            self.assertTrue(event.read_bytes().startswith(b"add"))
            self.request(b, b"touchpad 0")
            self.assertFalse((self.root / "etc/bananui/touchpad-off").exists())
            self.request(b, b"led-grant")
            self.assertEqual(stat.S_IMODE(led.stat().st_mode), 0o664)
            a.settimeout(32)
            self.assertEqual(a.recv(1024), b"ok")
            self.assertEqual([p.read_bytes() for p in (wlan, bt, other)], [b"0", b"0", b"0"])

    @contextlib.contextmanager
    def supplicant(self):
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as wpa:
            wpa.settimeout(2)
            wpa.bind(str(self.root / "run/wpa_supplicant/wlan0"))
            yield wpa

    def wpa_step(self, wpa, expected, reply):
        command, peer = wpa.recvfrom(1024)
        # Report a generic mismatch so this helper never prints a key.
        self.assertTrue(command == expected, "unexpected supplicant command")
        if reply is not None:
            wpa.sendto(reply, peer)
        return peer

    def test_wifi_current_and_tables(self):
        self.start()
        name = '例 SSID "with space"'
        name_hex = name.encode().hex().encode()
        encoded = rb'\xe4\xbe\x8b SSID \"with space\"'
        scan_header = b"bssid / frequency / signal level / flags / ssid\n"
        list_header = b"network id / ssid / bssid / flags\n"
        with self.supplicant() as wpa, self.connect() as client, self.connect() as other:
            client.sendall(b"wifi-current")
            self.wpa_step(wpa, b"STATUS", b"ssid=" + encoded + b"\nwpa_state=COMPLETED\n")
            self.wpa_step(wpa, b"SIGNAL_POLL", b"RSSI=-47\n")
            self.assertEqual(client.recv(128), b"ok COMPLETED -47 " + name_hex)
            client.sendall(b"wifi-current")
            self.wpa_step(wpa, b"STATUS", b"wpa_state=DISCONNECTED\n")
            self.assertEqual(client.recv(128), b"ok DISCONNECTED -90 -")

            for scan_reply, expected in [(b"OK\n", b"ok"), (b"FAIL-BUSY\n", b"err busy")]:
                client.sendall(b"wifi-scan")
                self.wpa_step(wpa, b"SCAN", scan_reply)
                self.assertEqual(client.recv(128), expected)

            client.sendall(b"wifi-results")
            stem = b"02:00:00:00:00:01\t2412\t"
            rows = [
                stem + b"-66\t[ESS]\t" + encoded,
                stem + b"-39\t[WPA2-SAE-CCMP][ESS]\t" + encoded,
                stem + b"-20\t[ESS]\t",
                stem + b"-40\t[WPA2-EAP-CCMP]\tExample-EAP",
                stem + b"-41\t[WEP]\tExample-WEP",
                stem + b"-42\t[WPA2-PSK-CCMP]\tExample-PSK",
                stem + b"-43\t[ESS]\tExample-Open",
            ]
            rows += [stem + f"-{50+i}\t[ESS]\tExample-{i:02}".encode() for i in range(30)]
            # This extra row looks stronger than all the others, but is incomplete.
            rows += [stem + b"-1\t[ESS]\tcut-off"]
            self.wpa_step(wpa, b"SCAN_RESULTS", scan_header + b"\n".join(rows))
            self.assertEqual(client.recv(128), b"ok 24")
            self.request(other, b"wifi-result 0", b"err index")
            self.request(client, b"wifi-result 0", b"ok -39 sae " + name_hex)
            for i, (rssi, security, label) in enumerate([
                (-40, b"eap", b"Example-EAP"), (-41, b"wep", b"Example-WEP"),
                (-42, b"psk", b"Example-PSK"), (-43, b"open", b"Example-Open"),
                (-50, b"open", b"Example-00"),
            ], 1):
                self.request(client, f"wifi-result {i}".encode(),
                             b"ok %d %s %s" % (rssi, security, label.hex().encode()))
            self.request(client, b"wifi-result 24", b"err index")
            self.request(client, b"wifi-result -1", b"err index")
            # recv(MSG_TRUNC) still exposes complete rows from the first 4096 bytes.
            client.sendall(b"wifi-results")
            self.wpa_step(wpa, b"SCAN_RESULTS", scan_header + rows[1] + b"\n" +
                          stem + b"-1\t[ESS]\t" + b"x" * 4096 + b"\n")
            self.assertEqual(client.recv(128), b"ok 1")
            self.request(client, b"wifi-result 1", b"err index")

            client.sendall(b"wifi-networks")
            networks = [b"3\t" + encoded + b"\tany\t[CURRENT]", b"8\tExample-8\tany\t[DISABLED]"]
            networks += [f"{i}\tExample-{i}\tany\t".encode() for i in range(10, 38)]
            self.wpa_step(wpa, b"LIST_NETWORKS", list_header + b"\n".join(networks) + b"\n")
            self.assertEqual(client.recv(128), b"ok 24")
            self.request(client, b"wifi-network 0", b"ok 3 current " + name_hex)
            self.request(client, b"wifi-network 1", b"ok 8 disabled " + b"Example-8".hex().encode())
            self.request(client, b"wifi-network 2", b"ok 10 - " + b"Example-10".hex().encode())
            self.request(other, b"wifi-network 0", b"err index")

    def test_wifi_add_remove_and_cleanup(self):
        self.start()
        name = '例 SSID "with space"'
        name_hex = name.encode().hex().encode()
        list_header = b"network id / ssid / bssid / flags\n"
        encoded = rb'\xe4\xbe\x8b SSID \"with space\"'
        passphrase = b'example "pass" \x5c'
        with self.supplicant() as wpa, self.connect() as client, self.connect() as fast:
            client.sendall(b"wifi-add " + name_hex + b" " + passphrase.hex().encode())
            self.wpa_step(wpa, b"LIST_NETWORKS", list_header +
                          b"1\tExample-1\tany\t[DISABLED]\n" +
                          b"2\t" + encoded + b"\tany\t[CURRENT]\n")
            self.wpa_step(wpa, b"ADD_NETWORK", b"3\n")
            self.wpa_step(wpa, b"SET_NETWORK 3 ssid " + name_hex, b"OK\n")
            self.wpa_step(wpa, b'SET_NETWORK 3 psk "' + passphrase + b'"', b"OK\n")
            self.wpa_step(wpa, b"GET_NETWORK 1 priority", b"10")
            self.wpa_step(wpa, b"SET_NETWORK 3 priority 11", b"OK\n")
            self.wpa_step(wpa, b"SELECT_NETWORK 3", b"OK\n")
            self.wpa_step(wpa, b"REMOVE_NETWORK 2", b"OK\n")
            self.wpa_step(wpa, b"ENABLE_NETWORK 1 no-connect", b"OK\n")
            peer = self.wpa_step(wpa, b"SAVE_CONFIG", None)
            self.request(fast, b"wakelock call on")
            self.request(fast, b"wifi-remove 3", b"err busy")
            wpa.sendto(b"OK\n", peer)
            self.assertEqual(client.recv(128), b"ok 3")

            client.sendall(b"wifi-remove 3")
            self.wpa_step(wpa, b"REMOVE_NETWORK 3", b"OK\n")
            self.wpa_step(wpa, b"SAVE_CONFIG", b"OK\n")
            self.assertEqual(client.recv(128), b"ok")

            client.sendall(b"wifi-add " + name_hex + b" -")
            self.wpa_step(wpa, b"LIST_NETWORKS", list_header +
                          b"2\t" + encoded + b"\tany\t[CURRENT]\n")
            self.wpa_step(wpa, b"ADD_NETWORK", b"4\n")
            self.wpa_step(wpa, b"SET_NETWORK 4 ssid " + name_hex, b"OK\n")
            self.wpa_step(wpa, b"SET_NETWORK 4 key_mgmt NONE", b"OK\n")
            self.wpa_step(wpa, b"SET_NETWORK 4 priority 1", b"OK\n")
            self.wpa_step(wpa, b"SELECT_NETWORK 4", b"FAIL\n")
            self.wpa_step(wpa, b"REMOVE_NETWORK 4", b"OK\n")
            self.assertEqual(client.recv(128), b"err configure")

            max_ssid = (b"Example-" + b"X" * 24).hex().encode()
            max_key = b"example-" + b"a" * 55
            client.sendall(b"wifi-add-sae " + max_ssid + b" " + max_key.hex().encode())
            self.wpa_step(wpa, b"LIST_NETWORKS", list_header)
            self.wpa_step(wpa, b"ADD_NETWORK", b"5\n")
            self.wpa_step(wpa, b"SET_NETWORK 5 ssid " + max_ssid, b"OK\n")
            self.wpa_step(wpa, b'SET_NETWORK 5 psk "' + max_key + b'"', b"OK\n")
            self.wpa_step(wpa, b"SET_NETWORK 5 key_mgmt SAE", b"OK\n")
            self.wpa_step(wpa, b"SET_NETWORK 5 ieee80211w 2", b"OK\n")
            self.wpa_step(wpa, b"SET_NETWORK 5 priority 1", b"OK\n")
            self.wpa_step(wpa, b"SELECT_NETWORK 5", b"OK\n")
            self.wpa_step(wpa, b"SAVE_CONFIG", b"FAIL\n")
            self.assertEqual(client.recv(128), b"err save")

    def test_wifi_select(self):
        self.start()
        list_header = b"network id / ssid / bssid / flags\n"
        rows = (b"0\tExample-0\tany\t[DISABLED]\n1\tExample-1\tany\t[CURRENT]\n" +
                b"2\tExample-2\tany\t[DISABLED]\n")
        with self.supplicant() as wpa, self.connect() as client:
            client.sendall(b"wifi-select 2")
            self.wpa_step(wpa, b"LIST_NETWORKS", list_header + rows)
            self.wpa_step(wpa, b"GET_NETWORK 0 priority", b"10\n")
            self.wpa_step(wpa, b"GET_NETWORK 1 priority", b"-3")
            self.wpa_step(wpa, b"SET_NETWORK 2 priority 11", b"OK\n")
            self.wpa_step(wpa, b"SELECT_NETWORK 2", b"OK\n")
            self.wpa_step(wpa, b"ENABLE_NETWORK 0 no-connect", b"OK\n")
            self.wpa_step(wpa, b"ENABLE_NETWORK 1 no-connect", b"OK\n")
            self.wpa_step(wpa, b"SAVE_CONFIG", b"OK\n")
            self.assertEqual(client.recv(128), b"ok")

            client.sendall(b"wifi-select 7")
            self.wpa_step(wpa, b"LIST_NETWORKS", list_header + rows)
            self.assertEqual(client.recv(128), b"err unknown")

            client.sendall(b"wifi-select 0")
            self.wpa_step(wpa, b"LIST_NETWORKS", list_header + rows)
            self.wpa_step(wpa, b"GET_NETWORK 1 priority", b"FAIL\n")
            self.assertEqual(client.recv(128), b"err response")

    def test_wifi_validation(self):
        self.start()
        with self.supplicant() as wpa, self.connect() as client:
            for req in (
                b"wifi-add  -", b"wifi-add 1 -", b"wifi-add FF -", b"wifi-add gg -",
                b"wifi-add " + b"41" * 33 + b" -", b"wifi-add 41",
                b"wifi-add 41 616263", b"wifi-add 41 616263646566670a",
                b"wifi-add 41 616263646566677f", b"wifi-add 41 6162636465666780",
                b"wifi-add 41 +", b"wifi-add-sae 41 -", b"wifi-add 41 - extra",
                b"wifi-remove -1", b"wifi-remove +1", b"wifi-remove 2147483648",
                b"wifi-remove 1 2", b"wifi-add 41 " + b"61" * 64,
                b"wifi-select", b"wifi-select -1", b"wifi-select x", b"wifi-select 1 2",
            ):
                self.request(client, req, b"error invalid")
            wpa.setblocking(False)
            with self.assertRaises(BlockingIOError):
                wpa.recvfrom(1024)

    def test_wifi_mutation_finishes_after_disconnect(self):
        self.start()
        with self.supplicant() as wpa, self.connect() as client, self.connect() as fast:
            client.sendall(b"wifi-add 4578616d706c65 -")
            self.wpa_step(wpa, b"LIST_NETWORKS", b"network id / ssid / bssid / flags\n")
            client.close()
            self.wpa_step(wpa, b"ADD_NETWORK", b"6\n")
            self.wpa_step(wpa, b"SET_NETWORK 6 ssid 4578616d706c65", b"OK\n")
            self.wpa_step(wpa, b"SET_NETWORK 6 key_mgmt NONE", b"OK\n")
            self.wpa_step(wpa, b"SET_NETWORK 6 priority 1", b"OK\n")
            self.wpa_step(wpa, b"SELECT_NETWORK 6", b"OK\n")
            self.wpa_step(wpa, b"SAVE_CONFIG", b"OK\n")
            self.request(fast, b"wakelock call on")

    def test_wifi_and_slow_client(self):
        self.start()
        with contextlib.ExitStack() as stack:
            wpa = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM))
            wpa.settimeout(2)
            wpa.bind(str(self.root / "run/wpa_supplicant/wlan0"))
            slow, busy, fast = [stack.enter_context(self.connect()) for _ in range(3)]
            start = time.monotonic()
            slow.sendall(b"wifi-status")
            data, slow_addr = wpa.recvfrom(1024)
            self.assertEqual(data, b"STATUS")
            self.assertEqual(stat.S_IMODE(Path(slow_addr).parent.stat().st_mode), 0o700)
            busy.sendall(b"wifi-status")
            data, addr = wpa.recvfrom(1024)
            self.assertEqual(data, b"STATUS")
            wpa.sendto(b"ssid=private\nbssid=private\nwpa_state=COMPLETED\n", addr)
            self.assertEqual(wpa.recvfrom(1024), (b"SIGNAL_POLL", addr))
            wpa.sendto(b"RSSI=-62\nLINKSPEED=72\n", addr)
            self.assertEqual(busy.recv(1024), b"ok wpa_state=COMPLETED rssi=-62")
            self.request(fast, b"wakelock call on")
            self.assertLess(time.monotonic() - start, 0.8)
            self.assertEqual(slow.recv(1024), b"error wifi-timeout")
            self.assertLess(time.monotonic() - start, 1.5)
            self.assertFalse(Path(slow_addr).exists())


if __name__ == "__main__":
    result = unittest.main(exit=False).result
    if len(result.skipped) == result.testsRun:
        sys.exit(77)
    sys.exit(0 if result.wasSuccessful() else 1)
