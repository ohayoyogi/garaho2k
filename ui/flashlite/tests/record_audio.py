#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0
"""Record and check the Flash Lite audio lifecycle on two private D-Bus buses."""

import argparse
from array import array
from contextlib import contextmanager, redirect_stdout
import io
import math
import os
from pathlib import Path
import queue
import re
import subprocess
import sys
import threading
import time
import wave

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop, threads_init
from gi.repository import GLib

import wavcheck

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS.parents[1] / "flashlite-standby"))
from make_sound_corpus import FPS, PCM_FLAGS, RATE, action, define_sound, main as corpus, pcm, start_sound
from swfgen.avm1 import Assembler, record
from swfgen.core import U16, U32, movie, tag

FEEDBACK = "org.sigxcpu.Feedback"
FEEDBACK_PATH = "/org/sigxcpu/Feedback"
MM = "org.freedesktop.ModemManager1"
ROOT = "/org/freedesktop/ModemManager1"
MODEM_PATH = ROOT + "/Modem/0"
CALL_PATH = ROOT + "/Call/0"
VOICE = MM + ".Modem.Voice"
CALL = MM + ".Call"
PROPERTIES = "org.freedesktop.DBus.Properties"
OBJECT_MANAGER = "org.freedesktop.DBus.ObjectManager"

OPEN = "PCM 開始"
CLOSE = "PCM を閉じました"
IDLE = CLOSE + "（無音 1500 ms）"
SUPPRESSED = CLOSE + "（抑止）"
ALLOW = "音声: 抑止解除"
COMPLETE = "fscommand2 ProbeSoundComplete"


@contextmanager
def private_bus():
    with subprocess.Popen(["dbus-daemon", "--session", "--nofork", "--print-address=1"],
                          stdout=subprocess.PIPE, text=True) as bus:
        try:
            address = bus.stdout.readline().strip()
            if not address:
                raise RuntimeError("private dbus-daemon failed")
            yield address
        finally:
            bus.terminate()
            bus.wait(timeout=5)


class Properties(dbus.service.Object):
    @dbus.service.method(PROPERTIES, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        return self.properties()[interface][name]

    @dbus.service.signal(PROPERTIES, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass


class Feedback(Properties):
    def __init__(self, address, profile):
        self.profile = profile
        super().__init__(dbus.bus.BusConnection(address), FEEDBACK_PATH)
        self.owner = dbus.service.BusName(FEEDBACK, self.connection)

    def properties(self):
        return {FEEDBACK: {"Profile": dbus.String(self.profile)}}

    def set_profile(self, profile, invalidate=False):
        self.profile = profile
        changed = {} if invalidate else self.properties()[FEEDBACK]
        self.PropertiesChanged(FEEDBACK, changed, ["Profile"] if invalidate else [])

    def close(self):
        self.connection.close()


class Call(Properties):
    def __init__(self, owner, state):
        self.state = state
        super().__init__(owner, CALL_PATH)

    def properties(self):
        return {CALL: {"State": dbus.Int32(self.state)}}

    def set_state(self, state):
        self.state = state
        self.PropertiesChanged(CALL, self.properties()[CALL], [])


class Voice(Properties):
    def __init__(self, owner):
        self.call = None
        super().__init__(owner, MODEM_PATH)

    def properties(self):
        calls = [dbus.ObjectPath(CALL_PATH)] if self.call else []
        return {VOICE: {"Calls": dbus.Array(calls, signature="o")}}

    @dbus.service.signal(VOICE, signature="o")
    def CallAdded(self, path):
        pass

    @dbus.service.signal(VOICE, signature="o")
    def CallDeleted(self, path):
        pass


class ModemManager(dbus.service.Object):
    def __init__(self, address):
        self.voice = None
        super().__init__(dbus.bus.BusConnection(address), ROOT)
        self.owner = dbus.service.BusName(MM, self.connection)

    @dbus.service.method(OBJECT_MANAGER, in_signature="", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {MODEM_PATH: self.voice.properties()} if self.voice else {}

    @dbus.service.signal(OBJECT_MANAGER, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, interfaces):
        pass

    @dbus.service.signal(OBJECT_MANAGER, signature="oas")
    def InterfacesRemoved(self, path, interfaces):
        pass

    def add_modem(self, state=None):
        self.voice = Voice(self.owner)
        if state is not None:
            self.voice.call = Call(self.owner, state)
        self.InterfacesAdded(MODEM_PATH, self.voice.properties())

    def remove_modem(self):
        if self.voice.call:
            self.voice.call.remove_from_connection()
        self.voice.remove_from_connection()
        self.voice = None
        self.InterfacesRemoved(MODEM_PATH, [VOICE])

    def add_call(self, state):
        self.voice.call = Call(self.owner, state)
        self.voice.CallAdded(CALL_PATH)
        self.voice.PropertiesChanged(VOICE, self.voice.properties()[VOICE], [])

    def delete_call(self):
        self.voice.call.remove_from_connection()
        self.voice.call = None
        self.voice.CallDeleted(CALL_PATH)
        self.voice.PropertiesChanged(VOICE, self.voice.properties()[VOICE], [])

    def close(self):
        self.connection.close()


class Recording:
    def __init__(self, player, out, env, film, name, frames, keys="", audio="alsa"):
        self.name = name
        self.out = out
        self.log = out / f"{name}.log"
        self.live = out / f"{name}-live.wav"
        self.wavs = []
        self.lines = []
        self.events = queue.Queue()
        self.begin = time.monotonic()
        audio_args = ["--audio", audio] if audio else []
        self.process = subprocess.Popen(
            [player, "--display", "none", "--renderer", "cpu", *audio_args, "--frames", str(frames),
             out / f"snd_{film}.swf"], stderr=subprocess.STDOUT, stdout=subprocess.PIPE,
            text=True, env=dict(env, FLASHLITE_TEST_WAV=str(self.live), FLASHLITE_KEYS=keys),
        )
        self.reader = threading.Thread(target=self.read)
        self.reader.start()

    def archive(self):
        if self.live.exists():
            path = self.out / f"{self.name}-{len(self.wavs) + 1}.wav"
            self.live.rename(path)
            self.wavs.append(path)

    def read(self):
        with self.process.stdout, self.log.open("w") as log:
            for line in self.process.stdout:
                elapsed = time.monotonic() - self.begin
                line = line.strip()
                log.write(f"{elapsed:8.3f} {line}\n")
                log.flush()
                if CLOSE in line:
                    # ALSA's file plugin truncates its target on each new open.
                    self.archive()
                self.lines.append((elapsed, line))
                self.events.put((elapsed, line))
        self.archive()
        self.events.put(None)

    def wait_log(self, text, timeout=4):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                entry = self.events.get(timeout=max(0, deadline - time.monotonic()))
            except queue.Empty:
                break
            if entry is None:
                break
            elapsed, line = entry
            if text in line:
                return elapsed
        raise AssertionError(f"{self.name}: missing {text!r}, see {self.log}")

    def at(self, elapsed):
        time.sleep(max(0, self.begin + elapsed - time.monotonic()))

    def __enter__(self):
        return self

    def __exit__(self, exc_type, *_):
        try:
            if exc_type is not None:
                self.process.terminate()
            status = self.process.wait(timeout=12)
        finally:
            if self.process.poll() is None:
                self.process.kill()
                self.process.wait()
            self.reader.join(timeout=3)
        if exc_type is None:
            assert status == 0, f"{self.name}: player exit {status}, see {self.log}"

    def check_wavs(self, tones):
        assert len(self.wavs) == len(tones), (self.name, self.wavs, tones)
        openings = [line for _, line in self.lines if OPEN in line]
        assert len(openings) == len(tones), (self.name, openings)
        assert all("48000 Hz 2 ch I16" in line for line in openings), openings
        for wav, (hz, low, high, nominal_peak) in zip(self.wavs, tones, strict=True):
            summary = io.StringIO()
            with redirect_stdout(summary):
                wavcheck.report(str(wav), -60)
            report = summary.getvalue()
            wav.with_suffix(".txt").write_text(report)
            assert report.startswith("48000 Hz, 2 ch, S16,"), report
            intervals = re.findall(r"([\d.]+)–([\d.]+) s  audio, ~([\d.]+) Hz", report)
            assert len(intervals) == 1, (wav.name, report)
            start, end, frequency = map(float, intervals[0])
            peak = float(re.search(r"peak ([\d.]+)", report)[1])
            assert low <= end - start <= high, (wav.name, report)
            assert abs(frequency - hz) < 12, (wav.name, report)
            assert abs(peak - nominal_peak) < 0.015, (wav.name, report)
        print(f"{self.name}: OK", flush=True)

    def check_completion(self):
        assert sum(COMPLETE in line for _, line in self.lines) == 1, self.log


def probe(name):
    return Assembler().push(name, 1).op("fscommand2").op("pop")


def make_probes(out):
    corpus(out)
    count = RATE // 2
    define = define_sound(1, PCM_FLAGS, count, pcm(440, 0, count))
    export = tag(56, U16(1) + U16(1) + b"tone\0")
    # DefineFunction's action length excludes the body, even in SWF 6.
    body = probe("ProbeSoundComplete").assemble()
    assign = Assembler().push("probe", 0, "Sound").op("new_object").op("set_variable")
    assign.push("probe").op("get_variable").push("onSoundComplete")
    setup = assign.assemble(end=False) + record(0x9B, b"\0" + U16(0) + U16(len(body))) + body
    start = Assembler().op("set_member")
    for method, args in [("attachSound", ("tone",)), ("start", ())]:
        start.push(*args, len(args), "probe").op("get_variable").push(method).op("call_method").op("pop")
    (out / "snd_complete.swf").write_bytes(movie(6, FPS, 1, [
        define, export, tag(12, setup + start.op("stop").assemble()), tag(1),
    ]))

    block = RATE // FPS
    tags = [tag(18, bytes([PCM_FLAGS & 15, PCM_FLAGS]) + U16(block))]
    for frame in range(3 * FPS):
        tags.append(tag(19, pcm(880, frame * block, block)))
        if (frame + 1) % FPS == 0:
            tags.append(action(probe(f"ProbeFrame{frame + 1}")))
        tags.append(tag(1))
    tags.extend([action(Assembler().op("stop")), tag(1)])
    (out / "snd_marked.swf").write_bytes(movie(6, FPS, 3 * FPS + 1, tags))

    # At 1 fps each headless wait leaves a whole second without a player tick.
    # Mark the actual frame boundaries so an audio wakeup cannot advance them.
    slow = [tag(18, bytes([PCM_FLAGS & 15, PCM_FLAGS]) + U16(RATE))]
    idle = [define_sound(1, PCM_FLAGS, RATE * 3 // 4, pcm(440, 0, RATE * 3 // 4)), start_sound(1)]
    for frame in range(4):
        slow.append(tag(19, pcm(880, frame * RATE, RATE)))
        for track in (slow, idle):
            track.extend([action(probe(f"ProbeSlow{frame + 1}")), tag(1)])
    (out / "snd_slow.swf").write_bytes(movie(6, 1, 4, slow))
    (out / "snd_idle.swf").write_bytes(movie(6, 1, 4, idle))

    # An in-point at 1/8 s starts in the 440 Hz section. The old 8-bit seek
    # doubles the byte offset and lands in the 880 Hz section instead.
    tone = bytes(127 + round(63 * math.sin(math.tau * (440 if i < RATE // 4 else 880) * i / RATE))
                 for i in range(count))
    (out / "snd_seek.swf").write_bytes(movie(4, FPS, 1, [
        define_sound(1, PCM_FLAGS & ~2, count, tone),
        tag(15, U16(1) + b"\x01" + U32(44_100 // 8)),
        action(Assembler().op("stop")), tag(1),
    ]))


def recorder(player, out, session, system):
    env = dict(os.environ, DBUS_SESSION_BUS_ADDRESS=session, DBUS_SYSTEM_BUS_ADDRESS=system,
               ALSA_CONFIG_PATH=str(TESTS / "asound-file.conf"), FLASHLITE_TRACE="1")
    env.pop("ALSA_CONFIG_DIR", None)

    def capture(film, name, frames, keys="", audio="alsa"):
        return Recording(player, out, env, film, name, frames, keys, audio)

    return capture


EVENT = (440, 0.44, 0.57, 0.25)


def check_playback(capture, expect_mm_log=True):
    with capture("idle", "idle-between-frames", 4) as rec:
        first = rec.wait_log(OPEN)
        third = rec.wait_log("fscommand2 ProbeSlow3")
        closed = rec.wait_log(IDLE)
        fourth = rec.wait_log("fscommand2 ProbeSlow4")
        assert third < closed < fourth - 0.2, (third, closed, fourth)
        assert 2.1 < closed - first < 2.8, (first, closed)
    rec.check_wavs([(440, 0.70, 0.80, 0.25)])

    with capture("event", "idle-and-missing-mm", 88, "45:1") as rec:
        first = rec.wait_log(OPEN)
        idle = rec.wait_log(IDLE)
        assert 1.8 < idle - first < 2.7, (first, idle)
        assert rec.wait_log(OPEN) > idle
        rec.wait_log(IDLE)
    rec.check_wavs([EVENT, EVENT])
    if expect_mm_log:
        assert sum("ModemManager が見つかりません" in line for _, line in rec.lines) == 1

    with capture("stream", "stream", 81) as rec:
        rec.wait_log(OPEN)
        rec.wait_log(IDLE, timeout=6)
    rec.check_wavs([(880, 2.89, 3.10, 0.25)])

    with capture("object", "object", 40) as rec:
        rec.wait_log(OPEN)
        rec.wait_log(IDLE)
    rec.check_wavs([(440, 0.44, 0.57, 0.125)])

    with capture("complete", "complete", 23) as rec:
        first = rec.wait_log(OPEN)
        assert 0.33 < rec.wait_log(COMPLETE) - first < 0.85
    rec.check_completion()
    rec.check_wavs([EVENT])

    with capture("complete", "complete-no-pcm", 12, audio="alsa:missing-test-pcm") as rec:
        rec.wait_log("PCM を開けません")
        rec.wait_log(COMPLETE)
    rec.check_completion()
    rec.check_wavs([])

    with capture("seek", "seek-8bit", 21) as rec:
        rec.wait_log(OPEN)
    assert len(rec.wavs) == 1
    with wave.open(str(rec.wavs[0]), "rb") as wav:
        rate = wav.getframerate()
        samples = array("h", wav.readframes(wav.getnframes()))
        if sys.byteorder == "big":
            samples.byteswap()
        channel = samples[::wav.getnchannels()]
    first = next(i for i, sample in enumerate(channel) if abs(sample) > 100)
    for offset, expected in [(0.02, 440), (0.18, 880)]:
        start = first + round(rate * offset)
        window = channel[start:start + rate // 20]
        rises = sum(a <= 0 < b for a, b in zip(window, window[1:]))
        assert abs(rises * 20 - expected) <= 20, (offset, rises, expected)
    print("seek-8bit: OK", flush=True)

    with capture("event", "default-audio", 21, audio=None) as rec:
        rec.wait_log(OPEN)
    rec.check_wavs([EVENT])

    with capture("marked", "no-audio", 65, audio="none") as rec:
        rec.wait_log("fscommand2 ProbeFrame45")
    rec.check_wavs([])

    with capture("complete", "complete-audio-none", 12, audio="none") as rec:
        rec.wait_log(COMPLETE)
    rec.check_completion()
    rec.check_wavs([])


def check_between_frames(capture, feedback):
    with capture("slow", "mute-between-frames", 4) as rec:
        first = rec.wait_log(OPEN)
        rec.at(first + 0.25)
        feedback.set_profile("quiet")
        feedback.set_profile("full")
        closed = rec.wait_log(SUPPRESSED)
        allowed = rec.wait_log(ALLOW)
        second = rec.wait_log("fscommand2 ProbeSlow2")
        assert closed <= allowed < first + 0.8, (first, closed, allowed)
        assert 0.85 < second - first < 1.2, (first, second)
    rec.check_wavs([(880, 0.10, 0.48, 0.25)])


def check_suppression(capture, session, system):
    feedback = Feedback(session, "full")
    mm = ModemManager(system)
    try:
        mm.add_modem()
        check_between_frames(capture, feedback)

        with capture("event", "quiet", 90, "15:1,30:1,50:1") as rec:
            first = rec.wait_log(OPEN)
            rec.at(first + 0.27)
            feedback.set_profile("quiet")
            assert rec.wait_log(SUPPRESSED) - first < 0.85
            rec.at(first + 1.45)
            feedback.set_profile("silent")
            rec.at(first + 2.55)
            feedback.set_profile("full", invalidate=True)
            allowed = rec.wait_log(ALLOW)
            assert rec.wait_log(OPEN) > allowed + 0.35
        rec.check_wavs([(440, 0.10, 0.42, 0.25), EVENT])

        with capture("event", "call", 93, "12:1,26:1,53:1") as rec:
            first = rec.wait_log(OPEN)
            rec.at(first + 0.27)
            mm.add_call(3)  # Ringing in.
            assert rec.wait_log(SUPPRESSED) - first < 0.85
            rec.at(first + 1.22)
            mm.voice.call.set_state(4)  # Active.
            rec.at(first + 2.35)
            mm.voice.call.set_state(7)  # Terminated, object still present.
            allowed = rec.wait_log(ALLOW)
            assert rec.wait_log(OPEN) > allowed + 0.5
        rec.check_wavs([(440, 0.10, 0.42, 0.25), EVENT])
        mm.delete_call()

        # Calls still lists this path, but Get(State) temporarily fails.
        # Restore the object silently so only a timed retry can release audio.
        mm.add_call(4)
        with capture("event", "call-read-retry", 63, "12:1,43:1") as rec:
            muted = rec.wait_log("音声: 抑止")
            mm.voice.call.remove_from_connection()
            mm.voice.PropertiesChanged(VOICE, mm.voice.properties()[VOICE], [])
            rec.at(muted + 1.0)
            restored = time.monotonic() - rec.begin
            mm.voice.call = Call(mm.owner, 7)
            allowed = rec.wait_log(ALLOW)
            assert restored <= allowed < restored + 1.5, (restored, allowed)
            assert rec.wait_log(OPEN) > allowed
        rec.check_wavs([EVENT])
        mm.delete_call()

        with capture("marked", "stream-suppressed", 65) as rec:
            first = rec.wait_log(OPEN)
            rec.at(first + 0.57)
            mm.add_call(3)
            rec.wait_log(SUPPRESSED)
            frame15 = rec.wait_log("fscommand2 ProbeFrame15")
            mm.voice.call.set_state(4)
            rec.at(frame15 + 0.35)
            mm.voice.call.set_state(7)
            rec.wait_log(ALLOW)
            frame30 = rec.wait_log("fscommand2 ProbeFrame30")
            frame45 = rec.wait_log("fscommand2 ProbeFrame45")
            assert 0.80 <= frame30 - frame15 <= 1.22, (frame15, frame30)
            assert 0.80 <= frame45 - frame30 <= 1.22, (frame30, frame45)
        rec.check_wavs([(880, 0.35, 0.77, 0.25)])
        mm.delete_call()

        with capture("complete", "complete-interrupted", 23) as rec:
            first = rec.wait_log(OPEN)
            rec.at(first + 0.23)
            feedback.set_profile("quiet")
            rec.wait_log(SUPPRESSED)
            assert rec.wait_log(COMPLETE) - first < 0.65
        rec.check_completion()
        rec.check_wavs([(440, 0.08, 0.40, 0.25)])

        with capture("complete", "complete-muted", 18) as rec:
            rec.wait_log(COMPLETE)
        rec.check_completion()
        rec.check_wavs([])

        # The initial Profile is quiet. Clearing it partway through a track
        # must neither start that track nor change the animation speed.
        with capture("marked", "stream-initially-quiet", 51) as rec:
            frame15 = rec.wait_log("fscommand2 ProbeFrame15")
            feedback.set_profile("full")
            rec.wait_log(ALLOW)
            frame45 = rec.wait_log("fscommand2 ProbeFrame45")
            assert 1.8 <= frame45 - frame15 <= 2.25, (frame15, frame45)
        rec.check_wavs([])

        # A new owner must be read even if it sends no PropertiesChanged.
        feedback.close()
        feedback = Feedback(session, "full")
        mm.remove_modem()
        with capture("event", "owner-and-modem-changes", 87, "18:1,36:1,53:1,72:1") as rec:
            first = rec.wait_log(OPEN)
            rec.at(first + 0.24)
            mm.add_modem(5)  # InterfacesAdded with an already held call.
            rec.wait_log(SUPPRESSED)
            rec.at(first + 1.55)
            mm.remove_modem()
            rec.wait_log(ALLOW)
            second = rec.wait_log(OPEN)
            rec.at(second + 0.24)
            mm.close()
            mm = ModemManager(system)
            mm.add_modem(6)  # New owner with an already waiting call.
            rec.wait_log(SUPPRESSED)
            rec.at(first + 3.05)
            mm.delete_call()
            rec.wait_log(ALLOW)
            third = rec.wait_log(OPEN)
            rec.at(third + 0.24)
            feedback.close()
            feedback = Feedback(session, "silent")
            rec.wait_log(SUPPRESSED)
            rec.at(third + 0.70)
            feedback.close()
            feedback = Feedback(session, "full")
            rec.wait_log(ALLOW)
            rec.wait_log(OPEN)
        rec.check_wavs([(440, 0.10, 0.42, 0.25), (440, 0.10, 0.44, 0.25),
                        (440, 0.10, 0.42, 0.25), EVENT])
    finally:
        feedback.close()
        mm.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path)
    parser.add_argument("out", type=Path, help="new directory for the generated SWFs, WAVs and logs")
    parser.add_argument("--alsa-only", action="store_true",
                        help="run playback checks with both D-Bus addresses unavailable")
    args = parser.parse_args()
    if not __debug__:
        parser.error("run without -O so that checks are enabled")
    snd = Path("/dev/snd")
    if snd.exists() and any(snd.iterdir()):
        parser.error("run with /dev/snd hidden or empty")
    out = args.out.resolve()
    out.mkdir(parents=True)
    make_probes(out)
    player = args.player.resolve(strict=True)
    if args.alsa_only:
        address = f"unix:path={out / 'no-bus.sock'}"
        check_playback(recorder(player, out, address, address), expect_mm_log=False)
        return
    DBusGMainLoop(set_as_default=True)
    threads_init()
    loop = GLib.MainLoop()
    worker = threading.Thread(target=loop.run)
    with private_bus() as session, private_bus() as system:
        worker.start()
        try:
            capture = recorder(player, out, session, system)
            check_playback(capture)
            check_suppression(capture, session, system)
        finally:
            loop.quit()
            worker.join()


if __name__ == "__main__":
    main()
