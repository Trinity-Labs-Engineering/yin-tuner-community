#!/usr/bin/env python3
"""Run the actual HTTP/JACK service against an isolated dummy JACK server.

Usage: python3 tests/service_smoke.py build/native/bin/houston_tuner_service
No sound hardware or existing JACK graph is used.
"""
import array
import ctypes as c
import json
import math
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request


def main():
    binary = str(Path(sys.argv[1]).resolve())
    server_name = f"tuner-test-{os.getpid()}"
    os.environ["JACK_DEFAULT_SERVER"] = server_name
    rate = 48000
    lib = c.CDLL("libjack.so.0")
    lib.jack_client_open.restype = c.c_void_p
    lib.jack_client_open.argtypes = [c.c_char_p, c.c_int, c.POINTER(c.c_int)]
    lib.jack_port_register.restype = c.c_void_p
    lib.jack_port_register.argtypes = [c.c_void_p, c.c_char_p, c.c_char_p, c.c_ulong, c.c_ulong]
    lib.jack_port_get_buffer.restype = c.c_void_p
    lib.jack_port_get_buffer.argtypes = [c.c_void_p, c.c_uint]
    lib.jack_port_name.restype = c.c_char_p
    lib.jack_port_name.argtypes = [c.c_void_p]
    callback_type = c.CFUNCTYPE(c.c_int, c.c_uint, c.c_void_p)
    lib.jack_set_process_callback.argtypes = [c.c_void_p, callback_type, c.c_void_p]
    for name in ("jack_activate", "jack_deactivate", "jack_client_close"):
        getattr(lib, name).argtypes = [c.c_void_p]
    lib.jack_connect.argtypes = [c.c_void_p, c.c_char_p, c.c_char_p]
    lib.jack_disconnect.argtypes = [c.c_void_p, c.c_char_p, c.c_char_p]
    client = None
    service = None
    source = array.array("f", [0.0]) * rate
    position = 0
    with tempfile.TemporaryFile(mode="w+") as log:
        jack = subprocess.Popen(["jackd", "--no-realtime", "--name", server_name,
                                 "-d", "dummy", "--rate", str(rate), "--period", "256"],
                                stdout=log, stderr=log)
        try:
            time.sleep(1.0)
            status = c.c_int()
            client = lib.jack_client_open(b"tuner_test_source", 1, c.byref(status))
            assert client, f"Cannot open isolated JACK client: {status.value}"
            port = lib.jack_port_register(client, b"out", b"32 bit float mono audio", 2, 0)
            assert port

            @callback_type
            def process(frames, _):
                nonlocal position
                data = source
                out = lib.jack_port_get_buffer(port, frames)
                count = min(frames, len(data) - position)
                c.memmove(out, data.buffer_info()[0] + position * 4, count * 4)
                if count < frames:
                    c.memset(out + count * 4, 0, (frames - count) * 4)
                position = min(position + frames, len(data))
                return 0

            assert lib.jack_set_process_callback(client, process, None) == 0
            assert lib.jack_activate(client) == 0
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                http_port = sock.getsockname()[1]
            service = subprocess.Popen([binary, "--port", str(http_port)], stdout=log, stderr=log)
            url = f"http://127.0.0.1:{http_port}"

            def state():
                with urllib.request.urlopen(url + "/state", timeout=2) as response:
                    return json.load(response)

            for _ in range(100):
                try:
                    state()
                    break
                except OSError:
                    assert service.poll() is None, "Service exited during startup"
                    time.sleep(0.05)
            else:
                raise AssertionError("Service did not start")
            out_name = lib.jack_port_name(port)
            assert lib.jack_connect(client, out_name, b"houston_tuner:signal_in") == 0

            def play(hz, amplitude=0.15):
                nonlocal source, position
                data = array.array("f", (amplitude * math.sin(2 * math.pi * hz * i / rate)
                                        for i in range(rate)))
                # Python holds the GIL while replacing both callback inputs.
                source, position = data, 0

            max_error = 0.0
            for midi in range(21, 109):
                play(0)
                time.sleep(0.07)
                assert not state()["tuner"]["detected"], f"Silence held before MIDI {midi}"
                play(440 * 2 ** ((midi - 69) / 12))
                start = time.monotonic()
                readings = []
                while time.monotonic() - start < 0.33:
                    tuner = state()["tuner"]
                    if tuner["detected"]:
                        assert tuner["midi_note"] == midi, (midi, tuner)
                        assert tuner["in_tune"], (midi, tuner)
                        max_error = max(max_error, abs(tuner["cents"]))
                        readings.append(tuner)
                    time.sleep(0.01)
                assert readings, f"No pitch for MIDI {midi}"

            play(440)
            time.sleep(0.25)
            assert state()["tuner"]["detected"]
            play(440, 0.003)
            time.sleep(0.15)
            assert state()["tuner"]["detected"], "Quiet note decay was cut off"
            play(0)
            time.sleep(0.08)
            assert not state()["tuner"]["detected"], "Silence held the decaying note"
            play(440, 0.003)
            time.sleep(0.25)
            assert not state()["tuner"]["detected"], "Quiet periodic bleed opened the gate"
            play(440)
            time.sleep(0.25)
            assert state()["tuner"]["detected"]
            assert lib.jack_disconnect(client, out_name, b"houston_tuner:signal_in") == 0
            time.sleep(0.08)
            assert not state()["tuner"]["detected"], "Disconnected input held a note"
            assert lib.jack_connect(client, out_name, b"houston_tuner:signal_in") == 0
            play(440)
            time.sleep(0.25)
            assert state()["tuner"]["detected"]

            # Stop the sample clock, not merely the source: the wall-clock
            # watchdog must still clear the HTTP state and stay responsive.
            jack.send_signal(signal.SIGSTOP)
            time.sleep(0.25)
            assert not state()["tuner"]["detected"], "Stopped callbacks held a note"
            jack.send_signal(signal.SIGCONT)
            print(f"HTTP/JACK: all 88 notes in tune; worst error {max_error:.3f} cents; "
                  "quiet input, disconnect and stopped-callback expiry passed")
        finally:
            jack.send_signal(signal.SIGCONT)
            if service:
                service.terminate()
                try:
                    service.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    service.kill()
                    service.wait()
                    raise AssertionError("Service hung during shutdown")
            if client:
                lib.jack_deactivate(client)
                lib.jack_client_close(client)
            jack.terminate()
            try:
                jack.wait(timeout=5)
            except subprocess.TimeoutExpired:
                jack.kill()
                jack.wait()
            if sys.exc_info()[0]:
                log.seek(0)
                print(log.read()[-8000:], file=sys.stderr)


if __name__ == "__main__":
    main()
