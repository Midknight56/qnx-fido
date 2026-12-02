# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
import functools
import operator
import queue
import re
import socket
import subprocess
import sys
import threading
import time
import os
from pathlib import Path
os.environ["PATH"] = str(Path(__file__).resolve().parents[3] / "tools") + os.pathsep + os.environ.get("PATH", "")  # PATH_TOOLS: repo copy of qvm first


MODULE = "/tmp/devh-link-t2.so"
MOUNT = "/dev/io-hid/devh-link-t2.so"
DESCRIPTOR = bytes.fromhex("06d0f10901a1010920150026ff00750895408102092195409102c0")
HEARTBEAT = bytes.fromhex("04000004")


def frame(kind, data):
    body = bytes((kind,)) + len(data).to_bytes(2, "big") + data
    return body + bytes((functools.reduce(operator.xor, body),))


def receive(sock, size):
    data = bytearray()
    while len(data) < size:
        # Acknowledge each part of a split reply promptly.
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_QUICKACK, 1)
        part = sock.recv(size - len(data))
        if not part:
            raise RuntimeError("output stream closed")
        data.extend(part)
    return data


def exchange(sock, generation, count, split_first=False):
    for seq in range(count):
        data = bytes(((seq >> (8 * (i % 2))) + 17 * i + generation) & 255 for i in range(64))
        packet = frame(2, data)
        if split_first and seq == 0:
            for chunk in (packet[:1], packet[1:3], packet[3:28], packet[28:]):
                sock.sendall(chunk)
                time.sleep(0.07)
        else:
            sock.sendall(packet)
        expected = frame(3, bytes(byte ^ 255 for byte in data))
        try:
            actual = receive(sock, len(expected))
        except TimeoutError as exc:
            raise RuntimeError(f"no complete output at device {generation}, report {seq}") from exc
        if actual != expected:
            raise RuntimeError(f"output byte differs at device {generation}, report {seq}")
    print(f"PASS T2: device {generation} exchanged {count} reports with every byte matched")


def run(machine):
    info = subprocess.check_output(["qvm", "info", machine], text=True)
    link = re.search(r"^serial_link_tcp=(\d+) ", info, re.MULTILINE)
    if not link:
        raise RuntimeError("machine needs the serial link option")
    port = int(link[1])
    sudo = ["qvm", "sudo", machine]
    client = subprocess.Popen(sudo + ["/tmp/t2_client"], stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True)
    events = queue.Queue()

    def read_events():
        for line in client.stdout:
            events.put(line.strip())
        events.put(None)

    threading.Thread(target=read_events, daemon=True).start()
    mounted = False

    def mount():
        nonlocal mounted
        subprocess.run(sudo + ["mount", "-T", "io-hid", MODULE], check=True)
        mounted = True

    def unmount():
        nonlocal mounted
        subprocess.run(sudo + ["umount", "-f", MOUNT], check=True)
        mounted = False

    def expect(want, timeout=10):
        try:
            actual = events.get(timeout=timeout)
        except queue.Empty as exc:
            raise RuntimeError(f"guest did not report {want}") from exc
        if actual is None:
            raise RuntimeError(f"guest client ended while waiting for {want}")
        if actual != want:
            raise RuntimeError(f"waiting for {want}, got {actual}")
        print(actual)

    def expect_live():
        try:
            event = events.get_nowait()
        except queue.Empty:
            return
        raise RuntimeError(f"guest left active state during idle: {event}")

    def connect():
        sock = socket.create_connection(("127.0.0.1", port), timeout=3)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        return sock

    def register(sock, generation):
        sock.sendall(frame(1, DESCRIPTOR))
        expect(f"READY {generation}")

    try:
        expect("WAITING")
        mount()
        with connect() as sock:
            register(sock, 1)
            exchange(sock, 1, 10000, split_first=True)
            for _ in range(6):
                sock.sendall(HEARTBEAT)
                time.sleep(1)
                expect_live()
            print("PASS T2: idle lease stayed live with heartbeats")
        expect("REMOVED 1")

        with connect() as sock:
            sock.sendall(frame(2, bytes(64)))
            sock.sendall(frame(1, bytes(len(DESCRIPTOR))))
            register(sock, 2)
            exchange(sock, 2, 1)
            sock.sendall(frame(2, bytes(64))[:12])
            time.sleep(0.07)
        expect("REMOVED 2")
        print("PASS T2: link loss cleared a partial report and woke the client")

        bad_check = frame(2, bytes(64))
        bad_check = bad_check[:-1] + bytes((bad_check[-1] ^ 1,))
        bad_frames = (
            ("bad check byte", bad_check),
            ("report over bounds", bytes.fromhex("020041")),
            ("report shorter than descriptor", bytes.fromhex("02003f")),
            ("wrong direction", bytes.fromhex("030040")),
        )
        for generation, (description, bad_frame) in enumerate(bad_frames, 3):
            with connect() as sock:
                register(sock, generation)
                sock.sendall(bad_frame)
                expect(f"REMOVED {generation}", timeout=3)
            print(f"PASS T2: rejected {description}")

        for generation in (7, 8):
            if not mounted:
                mount()
            with connect() as sock:
                register(sock, generation)
                exchange(sock, generation, 1)
                unmount()
                expect(f"REMOVED {generation}", timeout=3)
        expect("PASS T2: guest checked every input byte and woke on each removal")
        if client.wait(timeout=5):
            raise RuntimeError("guest client returned an error")
        print("PASS T2: fresh connections registered again after link loss and unmount")
    finally:
        try:
            if mounted:
                unmount()
        finally:
            if client.poll() is None:
                subprocess.run(sudo + ["slay", "-f", "t2_client"], check=False,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                client.terminate()
                client.wait(timeout=5)


if __name__ == "__main__":
    try:
        run(sys.argv[1])
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"FAIL T2: {error}")
