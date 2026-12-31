#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""In-memory Wi-Fi control socket for a disposable sysd root."""
import argparse
import re
import signal
import socket
from pathlib import Path

SCAN = [
    (b"Example-Home", -46, b"[WPA2-PSK-CCMP][ESS]"),
    ("カフェ_Guest".encode(), -68, b"[ESS]"),
    (b"Example-Office-5G-Long-Network", -83, b"[WPA2-PSK-CCMP][ESS]"),
    (b"Example-Enterprise", -76, b"[WPA2-EAP-CCMP][ESS]"),
]
OK = b"OK\n"
FAIL = b"FAIL\n"


def escape(ssid):
    return b"".join(
        bytes([c]) if 32 <= c <= 126 and c not in (34, 92)
        else f"\\x{c:02x}".encode()
        for c in ssid
    )


class Supplicant:
    def __init__(self):
        self.networks = {0: {"ssid": SCAN[0][0], "configured": True, "disabled": False, "priority": 0}}
        self.current = 0
        self.next_id = 1

    def reply(self, request):
        if request == b"STATUS":
            if self.current is None:
                return b"wpa_state=DISCONNECTED\n"
            return b"ssid=" + escape(self.networks[self.current]["ssid"]) + b"\nwpa_state=COMPLETED\n"
        if request == b"SIGNAL_POLL":
            if self.current is None:
                return FAIL
            ssid = self.networks[self.current]["ssid"]
            rssi = next((rssi for name, rssi, _ in SCAN if ssid == name), -65)
            return f"RSSI={rssi}\n".encode()
        if request == b"SCAN":
            return OK
        if request == b"SCAN_RESULTS":
            return b"bssid / frequency / signal level / flags / ssid\n" + b"".join(
                b"02:00:00:00:00:%02x\t2412\t%d\t%s\t%s\n" % (i, rssi, flags, escape(ssid))
                for i, (ssid, rssi, flags) in enumerate(SCAN, 1)
            )
        if request == b"LIST_NETWORKS":
            return b"network id / ssid / bssid / flags\n" + b"".join(
                b"%d\t%s\tany\t%s\n" % (i, escape(net["ssid"]),
                    b"[CURRENT]" if i == self.current else b"[DISABLED]" if net["disabled"] else b"")
                for i, net in self.networks.items()
            )
        if request == b"ADD_NETWORK":
            i = self.next_id
            self.next_id += 1
            self.networks[i] = {"ssid": b"", "configured": False, "disabled": True, "priority": 0}
            return f"{i}\n".encode()
        if request == b"SAVE_CONFIG":
            return OK

        command, _, args = request.partition(b" ")
        id_text, _, value = args.partition(b" ")
        if not id_text.isdigit():
            return FAIL
        i = int(id_text)
        net = self.networks.get(i)
        if net is None:
            return FAIL
        if command == b"REMOVE_NETWORK" and not value:
            del self.networks[i]
            if self.current == i:
                self.current = None
            return OK
        if command == b"SELECT_NETWORK" and not value and net["configured"] and net["ssid"]:
            for j, other in self.networks.items():
                other["disabled"] = j != i
            self.current = i
            return OK
        if command == b"GET_NETWORK" and value == b"priority":
            return b"%d" % net["priority"]
        if command == b"ENABLE_NETWORK" and value == b"no-connect":
            net["disabled"] = False
            return OK
        if command == b"SET_NETWORK":
            field, _, setting = value.partition(b" ")
            if field == b"priority" and re.fullmatch(rb"-?[0-9]+", setting):
                net["priority"] = int(setting)
                return OK
            if field == b"ssid" and re.fullmatch(rb"(?:[0-9a-f]{2}){1,32}", setting):
                net["ssid"] = bytes.fromhex(setting.decode("ascii"))
                return OK
            if ((field == b"psk" and re.fullmatch(rb'"[ -~]{8,63}"', setting)) or
                    (field == b"key_mgmt" and setting in (b"NONE", b"SAE"))):
                net["configured"] = True
                return OK
            if field == b"ieee80211w" and setting == b"2":
                return OK
        return FAIL


def stop(_signum, _frame):
    raise SystemExit


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    root = parser.parse_args().root.resolve(strict=True)
    if root == Path("/"):
        parser.error("use a disposable root directory")
    path = root / "run/wpa_supplicant/wlan0"
    path.parent.mkdir(parents=True, exist_ok=True)
    signal.signal(signal.SIGTERM, stop)
    wpa = Supplicant()
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sock:
        sock.bind(str(path))
        try:
            while True:
                request, peer = sock.recvfrom(4096)
                reply = wpa.reply(request) if request.isascii() else FAIL
                del request
                try:
                    sock.sendto(reply, peer)
                except (ConnectionRefusedError, FileNotFoundError):
                    pass
        finally:
            path.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
