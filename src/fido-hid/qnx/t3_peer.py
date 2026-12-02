# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
import functools
import operator
from pathlib import Path
import queue
import re
import select
import socket
import subprocess
import sys
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "host/hidlinkd"))
from softkey import SoftKey, reports
import os
os.environ["PATH"] = str(Path(__file__).resolve().parents[3] / "tools") + os.pathsep + os.environ.get("PATH", "")  # PATH_TOOLS: repo copy of qvm first


DESCRIPTOR = bytes.fromhex("06d0f10901a1010920150026ff00750895408102092195409102c0")
MODULE = "/tmp/devh-link-t3.so"
MOUNT = "/dev/io-hid/devh-link-t3.so"
RELEASE = "/tmp/keygate-t3-release"


def frame(kind, data=b""):
    body = bytes((kind,)) + len(data).to_bytes(2, "big") + data
    return body + bytes((functools.reduce(operator.xor, body),))


class Stream:
    def __init__(self, sock):
        self.sock = sock
        self.writes = threading.Lock()
        self.stop = threading.Event()
        self.key = SoftKey()

    def send(self, packet):
        with self.writes:
            self.sock.sendall(packet)

    def heartbeat(self):
        while not self.stop.wait(0.5):
            self.send(frame(4))

    def receive(self):
        packet = bytearray()
        while len(packet) < 68:
            data = self.sock.recv(68 - len(packet))
            if not data:
                raise RuntimeError("output stream closed")
            packet.extend(data)
        if packet[:3] != bytes((3, 0, 64)) or functools.reduce(operator.xor, packet):
            raise RuntimeError("invalid output frame")
        return bytes(packet[3:-1])

    def reply(self, packets):
        if isinstance(packets, bytes):
            packets = [packets]
        if packets:
            self.send(b"".join(frame(2, packet) for packet in packets))

    def exchange(self, command, payload_prefix, answer=True):
        packet = self.receive()
        if packet[4] != command or packet[7:7 + len(payload_prefix)] != payload_prefix:
            raise RuntimeError(f"unexpected report header {packet[4:12].hex()}")
        response = self.key.receive(packet)
        if answer:
            length = int.from_bytes(packet[5:7], "big")
            for _ in range((max(0, length - 57) + 58) // 59):
                response.extend(self.key.receive(self.receive()))
            self.reply(response)
        return packet, response

    def resync(self, channel, stale=None):
        packet = self.receive()
        if packet[:4] != channel or packet[4:7] != b"\x86\x00\x08":
            raise RuntimeError("expected INIT to resync the interrupted channel")
        if stale:
            self.reply(stale)
        self.reply(self.key.receive(packet))


def run(machine):
    info = subprocess.check_output(["qvm", "info", machine], text=True)
    link = re.search(r"^serial_link_tcp=(\d+) ", info, re.MULTILINE)
    if not link:
        raise RuntimeError("machine needs the serial link option")
    root = ["qvm", "sudo", machine]
    client = subprocess.Popen(root + ["/tmp/t3_client"], stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True)
    events = queue.Queue()

    def read_events():
        for line in client.stdout:
            line = line.strip()
            print(line)
            events.put(line)
        events.put(None)

    def expect(want):
        while True:
            try:
                actual = events.get(timeout=12)
            except queue.Empty as exc:
                raise RuntimeError(f"guest did not report {want}") from exc
            if actual is None or actual.startswith("FAIL "):
                raise RuntimeError(f"guest ended while waiting for {want}")
            if actual == want:
                return

    def release():
        subprocess.run(root + ["touch", RELEASE], check=True, timeout=5)

    threading.Thread(target=read_events, daemon=True).start()
    mounted = False
    try:
        expect("T3 WAITING")
        subprocess.run(root + ["mount", "-T", "io-hid", MODULE], check=True)
        mounted = True
        with socket.create_connection(("127.0.0.1", int(link[1])), timeout=12) as sock:
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            stream = Stream(sock)
            stream.send(frame(1, DESCRIPTOR))
            heartbeat = threading.Thread(target=stream.heartbeat)
            heartbeat.start()
            try:
                stream.exchange(0x86, b"\x3a\x60\x01")
                stream.exchange(0x86, b"\x3a\x60\x02")
                stream.exchange(0x81, b"\x00\x01\x02")
                stream.exchange(0xfe, b"")
                _, held = stream.exchange(0x81, b"H", answer=False)
                release()
                expect("T3 RELEASE HELD")
                if select.select([sock], [], [], 0)[0]:
                    raise RuntimeError("a queued request reached the wire before the held reply")
                stream.reply(held)
                stream.exchange(0x81, b"Q")
                cancelled, stale = stream.exchange(0x81, b"C", answer=False)
                release()
                expect("PASS T3: active cancel by the owner")
                stream.resync(cancelled[:4], stale)
                stream.exchange(0x81, b"S")
                command, _ = stream.exchange(0x90, b"\x04", answer=False)
                release()
                cancel, _ = stream.exchange(0x91, b"")
                if cancel[:4] != command[:4] or cancel[5:7] != b"\0\0":
                    raise RuntimeError("cancel was sent to the wrong channel or with a payload")
                stream.resync(command[:4])
                print("PASS T3: cancel report reached the key")
                packet, _ = stream.exchange(0x81, b"T", answer=False)
                for _ in range(4):
                    stream.reply(reports(int.from_bytes(packet[:4], "big"), 0xbb, b"\x01"))
                    stream.stop.wait(0.4)
                stream.resync(packet[:4])
                packet, _ = stream.exchange(0x81, b"G", answer=False)
                stream.reply(reports(int.from_bytes(packet[:4], "big"), 0x81, bytes(1024))[:1])
                stream.resync(packet[:4])
                stream.exchange(0x81, b"R", answer=False)
                release()
                expect("T3 REMOVE")
                if select.select([sock], [], [], 0)[0]:
                    raise RuntimeError("a queued request reached the wire before removal")
                stream.send(frame(2, bytes(63)))
                expect("PASS T3: removal ended active and queued requests")
                stream.key = SoftKey()
                stream.send(frame(1, DESCRIPTOR))
                stream.exchange(0x86, b"\x3a\x60\x03")
                expect("PASS T3: reinsertion reports a fresh generation and can exchange reports")
            finally:
                stream.stop.set()
                heartbeat.join()
        if client.wait(timeout=5):
            raise RuntimeError("guest client returned an error")
    finally:
        try:
            if mounted:
                subprocess.run(root + ["umount", "-f", MOUNT], check=True, timeout=10)
        finally:
            if client.poll() is None:
                subprocess.run(root + ["slay", "-f", "t3_client"], check=False,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=10)
                client.terminate()
                client.wait(timeout=5)


if __name__ == "__main__":
    try:
        run(sys.argv[1])
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"FAIL T3: {error}")
