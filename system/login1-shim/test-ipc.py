#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Fake login1 clients and MM bearers on an isolated private bus.
import errno
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

DBUS = "org.freedesktop.DBus"
LOGIN = "org.freedesktop.login1"
MANAGER = LOGIN + ".Manager"
MM = "org.freedesktop.ModemManager1"
ROOT = "/org/freedesktop/ModemManager1"
MODEM = MM + ".Modem"
MODEM_PATH = ROOT + "/Modem/0"
BEARER = MM + ".Bearer"
OBJECTS = DBUS + ".ObjectManager"
PROPERTIES = DBUS + ".Properties"
PATH = ROOT + "/Bearer/7"


def wait_for(check):
    until = time.monotonic() + 5
    while time.monotonic() < until:
        while GLib.MainContext.default().iteration(False):
            pass
        if check():
            return
        time.sleep(0.01)
    raise AssertionError("timed out waiting for expected state")


def fifo_rejections(binary, tmp):
    fifo = tmp / "fifo"
    os.mkfifo(fifo)
    symlink = tmp / "link"
    symlink.symlink_to(fifo)
    regular = tmp / "regular"
    regular.touch()
    paths = [symlink, regular]
    if os.getuid():
        paths.append(fifo)
    else:
        print("Skipping non-root FIFO ownership case when running as root")
    for path in paths:
        proc = subprocess.run([binary, path], capture_output=True, timeout=3)
        assert proc.returncode == 1 and b"invalid control FIFO" in proc.stderr


def owned(bus, name):
    return bus.call_sync(DBUS, "/org/freedesktop/DBus", DBUS, "NameHasOwner",
                         V("(s)", (name,)), None, Gio.DBusCallFlags.NONE, 1000).unpack()[0]


def login1(binary, tmp, bus, children):
    fifo = tmp / "fifo"
    os.mkfifo(fifo)
    log = tmp / "shim.log"
    with log.open("w") as output:
        children.append(subprocess.Popen([binary, fifo], stdout=output))
    wait_for(lambda: owned(bus, LOGIN))
    signals = []
    bus.signal_subscribe(LOGIN, MANAGER, "PrepareForSleep", "/org/freedesktop/login1",
                         None, Gio.DBusSignalFlags.NONE,
                         lambda conn, sender, path, iface, name, params, *data:
                         signals.append(params.unpack()[0]))

    def write(data):
        fd = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
        try:
            assert os.write(fd, data) == len(data)
        finally:
            os.close(fd)

    def inhibit(what="sleep", mode="delay"):
        reply, fds = bus.call_with_unix_fd_list_sync(
            LOGIN, "/org/freedesktop/login1", MANAGER, "Inhibit",
            V("(ssss)", (what, "test", "test", mode)), None,
            Gio.DBusCallFlags.NONE, 1000, None)
        return fds.get(reply.unpack()[0])

    fd = inhibit("idle:sleep")
    write(b"sleep" + b"x" * 512 + b"\nsleep\0\nunknown\nwake\nsleep\nsleep\n")
    wait_for(lambda: signals == [True])
    assert "slept" not in log.read_text()
    os.close(fd)
    wait_for(lambda: "slept (ready" in log.read_text())
    write(b"wake\nwake\n")
    wait_for(lambda: signals == [True, False])

    fd = inhibit()
    write(b"sleep\n")
    wait_for(lambda: "slept (timeout" in log.read_text())
    write(b"wake\n")
    wait_for(lambda: signals == [True, False, True, False])
    os.close(fd)

    fd = inhibit()
    write(b"sleep\nwake\nsleep\n")
    wait_for(lambda: signals == [True, False, True, False, True])
    write(b"wake\n")
    wait_for(lambda: signals == [True, False] * 3)
    os.close(fd)

    fd = inhibit("shutdown")
    fd_block = inhibit(mode="block")
    write(b"sleep\n")
    wait_for(lambda: "slept (no inhibitors)" in log.read_text())
    os.close(fd)
    os.close(fd_block)
    contents = log.read_text()
    assert contents.count("invalid control command") == 1
    assert contents.count("slept (ready") == 1
    assert contents.count("slept (timeout") == 1

    # A client taking an inhibitor after sleep must get its own notification.
    fd = inhibit()
    wait_for(lambda: signals == [True, False] * 3 + [True, True])
    assert log.read_text().count("slept (") == 3
    os.close(fd)
    wait_for(lambda: log.read_text().count("slept (ready") == 2)
    write(b"wake\n")
    wait_for(lambda: signals == [True, False] * 3 + [True, True, False])


def login1_rotation(binary, tmp, bus, children):
    fifo = tmp / "fifo"
    os.mkfifo(fifo)
    log = tmp / "shim.log"
    previous = tmp / "shim.log.1"
    limit = 256
    old_content = "x" * limit
    log.write_text(old_content)
    previous.write_text("older generation")
    children.append(subprocess.Popen([binary, fifo, "--log", log],
                                     env=dict(os.environ, LOGIN1_SHIM_LOG_LIMIT=str(limit))))
    wait_for(lambda: owned(bus, LOGIN) and previous.stat().st_size >= limit)
    assert previous.read_text().startswith(old_content)
    assert "login1 shim ready" in previous.read_text()

    fd = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
    try:
        asleep = False

        def transition(check):
            nonlocal asleep
            os.write(fd, b"wake\n" if asleep else b"sleep\n")
            asleep = not asleep
            wait_for(check)

        transition(lambda: log.exists() and "slept (no inhibitors)" in log.read_text())
        assert "PrepareForSleep" not in previous.read_text()

        # A directory at the backup path forces rename to fail.
        previous.unlink()
        previous.mkdir()
        with log.open("a") as output:
            output.write("x" * (limit - log.stat().st_size - 1))
        transition(lambda: log.stat().st_size == 0)
        assert previous.is_dir()
        transition(lambda: "slept (no inhibitors)" in log.read_text())
    finally:
        os.close(fd)


def mm_net(binary, tmp, bus, children):
    events = tmp / "events"
    hook = tmp / "hook"
    hook.write_text('#!/bin/sh\n'
                    '[ -e "$HOOK_EVENTS" ] || first=yes\n'
                    'printf "%s|%s|%s|%s|%s|%s\\n" "$1" "$IPV4_STATE" '
                    '"$IPV4_INTERFACE" "$IPV4_ADDRESS" "$IPV4_GATEWAY" "$IPV4_DNS" >> "$HOOK_EVENTS"\n'
                    '[ "${first:-}" != yes ]\n')
    hook.chmod(0o700)
    config = {
        "method": V("u", 2), "address": V("s", "192.0.2.2"),
        "prefix": V("u", 30), "gateway": V("s", "192.0.2.1"),
        "dns1": V("s", "192.0.2.3"),
    }
    values = {
        "Connected": V("b", False),
        "Interface": V("s", "wwan0"),
        "Ip4Config": V("a{sv}", config),
    }
    manager = Gio.DBusNodeInfo.new_for_xml(
        f'<node><interface name="{OBJECTS}"><method name="GetManagedObjects">'
        '<arg type="a{oa{sa{sv}}}" direction="out"/></method></interface></node>')
    modem = Gio.DBusNodeInfo.new_for_xml(
        f'<node><interface name="{MODEM}">'
        '<property name="Bearers" type="ao" access="read"/></interface></node>')
    bearer = Gio.DBusNodeInfo.new_for_xml(
        f'<node><interface name="{BEARER}">'
        '<property name="Connected" type="b" access="read"/>'
        '<property name="Interface" type="s" access="read"/>'
        '<property name="Ip4Config" type="a{sv}" access="read"/></interface></node>')
    modem_values = {"Bearers": V("ao", [PATH])}
    fetched = []

    def managed(*args):
        args[-1].return_value(V("(a{oa{sa{sv}}})", ({MODEM_PATH: {MODEM: modem_values}},)))

    def bearer_property(*args):
        fetched.append(args[-1])
        return values[args[-1]]

    bus.register_object(ROOT, manager.interfaces[0], managed, None, None)
    modem_id = bus.register_object(MODEM_PATH, modem.interfaces[0], None,
                                   lambda *args: modem_values[args[-1]], None)
    bearer_id = bus.register_object(PATH, bearer.interfaces[0], None, bearer_property, None)
    bus.call_sync(DBUS, "/org/freedesktop/DBus", DBUS, "RequestName", V("(su)", (MM, 4)),
                  None, Gio.DBusCallFlags.NONE, 1000)
    children.append(subprocess.Popen([binary, hook], env=dict(os.environ, HOOK_EVENTS=str(events))))
    wait_for(lambda: set(fetched) == set(values))

    def signal(path, iface, member, tuple_type, data):
        bus.emit_signal(None, path, iface, member, V(tuple_type, data))

    def changed(path, iface, properties, key, value):
        properties[key] = value
        signal(path, PROPERTIES, "PropertiesChanged", "(sa{sv}as)", (iface, {key: value}, []))

    active = PATH + "|active|wwan0|192.0.2.2/30|192.0.2.1|192.0.2.3"
    updated = PATH + "|active|wwan0|192.0.2.2/30|192.0.2.1|192.0.2.4"
    idle = PATH + "|idle||||"

    def expect(lines):
        wait_for(lambda: events.exists() and events.read_text().splitlines() == lines)

    changed(PATH, BEARER, values, "Connected", V("b", True))
    expect([active])
    # The unchanged bearer must be retried without any new property signal.
    expect([active, active])
    retried = [active, active]
    config["dns1"] = V("s", "192.0.2.4")
    changed(PATH, BEARER, values, "Ip4Config", V("a{sv}", config))
    expect(retried + [updated])
    changed(PATH, BEARER, values, "Connected", V("b", False))
    expect(retried + [updated, idle])
    changed(PATH, BEARER, values, "Connected", V("b", True))
    expect(retried + [updated, idle, updated])
    changed(MODEM_PATH, MODEM, modem_values, "Bearers", V("ao", []))
    expect(retried + [updated, idle, updated, idle])
    changed(MODEM_PATH, MODEM, modem_values, "Bearers", V("ao", [PATH]))
    expect(retried + [updated, idle, updated, idle, updated])
    bus.unregister_object(modem_id)
    bus.unregister_object(bearer_id)
    signal(ROOT, OBJECTS, "InterfacesRemoved", "(oas)", (MODEM_PATH, [MODEM]))
    before_swap = retried + [updated, idle, updated, idle, updated, idle]
    expect(before_swap)

    replacement = ROOT + "/Modem/1"
    new_bearer = ROOT + "/Bearer/8"
    values["Connected"] = V("b", False)
    modem_values["Bearers"] = V("ao", [new_bearer])
    bus.register_object(replacement, modem.interfaces[0], None,
                        lambda *args: modem_values[args[-1]], None)
    bus.register_object(new_bearer, bearer.interfaces[0], None, bearer_property, None)
    fetched.clear()
    signal(ROOT, OBJECTS, "InterfacesAdded", "(oa{sa{sv}})", (replacement, {MODEM: modem_values}))
    wait_for(lambda: set(fetched) == set(values))
    changed(new_bearer, BEARER, values, "Connected", V("b", True))
    new_active = updated.replace(PATH, new_bearer)
    expect(before_swap + [new_active])
    changed(new_bearer, BEARER, values, "Interface", V("s", "wwan0"))
    changed(new_bearer, BEARER, values, "Connected", V("b", False))
    expect(before_swap + [new_active, new_bearer + "|idle||||"])


def main():
    test, binary = sys.argv[1:]
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        if test == "fifo":
            fifo_rejections(binary, tmp)
            return
        with socket.socket(socket.AF_UNIX) as probe:
            try:
                probe.bind(str(tmp / "probe"))
            except OSError as error:
                if error.errno in (errno.EPERM, errno.EACCES):
                    print("Skipping private D-Bus test: Unix socket bind denied")
                    sys.exit(77)
                raise
        children = []
        try:
            daemon = subprocess.Popen(["dbus-daemon", "--session", "--nofork",
                                       "--print-address=1", "--address=unix:path=" + str(tmp / "bus")],
                                      stdout=subprocess.PIPE, text=True)
            children.append(daemon)
            address = daemon.stdout.readline().strip()
            assert address, "private bus did not start"
            os.environ["DBUS_SYSTEM_BUS_ADDRESS"] = address
            global Gio, GLib, V
            from gi.repository import Gio, GLib
            V = GLib.Variant
            bus = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
            {"login1": login1, "login1-rotation": login1_rotation,
             "mm-net": mm_net}[test](binary, tmp, bus, children)
        finally:
            for child in reversed(children):
                child.terminate()
                child.wait(timeout=3)


if __name__ == "__main__":
    main()
