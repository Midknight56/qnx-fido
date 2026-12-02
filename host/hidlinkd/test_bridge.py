# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
import functools
import hashlib
import operator
import os
from pathlib import Path
import pty
import select
import socket
import struct
import subprocess
import sys
import tempfile
import time
import tty
import unittest
from contextlib import contextmanager
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec


BRIDGE = Path(sys.argv.pop(1)).resolve()
KEY = Path(__file__).resolve().with_name("softkey.py")
DESCRIPTOR = bytes.fromhex("06d0f10901a1010920150026ff00750895408102092195409102c0")


def frame(kind, data):
    body = struct.pack(">BH", kind, len(data)) + data
    return body + bytes([functools.reduce(operator.xor, body, 0)])


def read_socket(peer, size):
    data = bytearray()
    while len(data) < size:
        part = peer.recv(size - len(data))
        if not part:
            raise EOFError("link closed before a full frame")
        data.extend(part)
    return bytes(data)


def reports(channel, command, payload):
    yield (channel + struct.pack(">BH", command, len(payload)) + payload[:57]).ljust(64, b"\0")
    for seq, offset in enumerate(range(57, len(payload), 59)):
        yield (channel + bytes([seq]) + payload[offset:offset + 59]).ljust(64, b"\0")


def exchange(peer, channel, command, payload):
    peer.sendall(b"".join(frame(3, part) for part in reports(channel, command, payload)))
    first = read_socket(peer, 68)
    if first[:8] != bytes.fromhex("020040") + channel + bytes([command]):
        raise AssertionError(f"unexpected reply header: {first[:8].hex()}")
    length = int.from_bytes(first[8:10], "big")
    data = bytearray(first[10:67])
    for seq in range((max(0, length - 57) + 58) // 59):
        continuation = read_socket(peer, 68)
        if continuation[:8] != bytes.fromhex("020040") + channel + bytes([seq]):
            raise AssertionError("unexpected continuation")
        data.extend(continuation[8:67])
    return bytes(data[:length])


class BridgeTest(unittest.TestCase):
    @contextmanager
    def connected(self, *args, **kwargs):
        with socket.socket() as server:
            server.bind(("127.0.0.1", 0))
            server.listen()
            server.settimeout(3)
            cmd = [BRIDGE, str(server.getsockname()[1]), *args]
            with subprocess.Popen(cmd, stderr=subprocess.PIPE, **kwargs) as process:
                try:
                    peer, _ = server.accept()
                    with peer:
                        peer.settimeout(3)
                        self.assertEqual(read_socket(peer, 31), frame(1, DESCRIPTOR))
                        yield peer, process
                    self.assertEqual(process.wait(timeout=3), 0, process.stderr.read())
                except TimeoutError:
                    if process.poll() is not None:
                        self.fail(f"bridge exited {process.returncode}: {process.stderr.read().decode().strip()}")
                    raise
                finally:
                    if process.poll() is None:
                        process.kill()

    def test_t0_stdin(self):
        data = bytes(range(64))
        with tempfile.TemporaryFile() as stream:
            stream.write(data)
            stream.seek(0)
            with self.connected(stdin=stream) as (peer, _):
                self.assertEqual(read_socket(peer, 68), frame(2, data))

    @contextmanager
    def idle_modes(self):
        master, slave = pty.openpty()
        try:
            tty.setraw(slave)
            yield (
                ("stdin", (), {"stdin": subprocess.PIPE}),
                ("hidraw", ("--hidraw", os.ttyname(slave)), {}),
                ("softkey", ("--softkey", KEY), {}),
            )
        finally:
            os.close(master)
            os.close(slave)

    def test_idle_heartbeats(self):
        with self.idle_modes() as modes:
            for mode, args, kwargs in modes:
                with self.subTest(mode=mode), self.connected(*args, **kwargs) as (peer, process):
                    peer.settimeout(1.5)
                    last = time.monotonic()
                    for _ in range(3):
                        try:
                            heartbeat = read_socket(peer, 4)
                        except TimeoutError:
                            self.fail("no heartbeat within 1.5 seconds")
                        now = time.monotonic()
                        self.assertEqual(heartbeat, bytes.fromhex("04000004"))
                        self.assertGreaterEqual(now - last, 0.75)
                        last = now
                    if mode == "stdin":
                        process.stdin.write(bytes(64))
                        process.stdin.flush()
                        self.assertEqual(read_socket(peer, 68), frame(2, bytes(64)))

    def test_partial_frame_reconnect(self):
        descriptor = frame(1, DESCRIPTOR)
        with self.idle_modes() as modes:
            for mode, args, kwargs in modes:
                with self.subTest(mode=mode), socket.socket() as server:
                    server.bind(("127.0.0.1", 0))
                    server.listen()
                    server.settimeout(3)
                    cmd = [BRIDGE, str(server.getsockname()[1]), *args]
                    with subprocess.Popen(cmd, stderr=subprocess.PIPE, **kwargs) as process:
                        try:
                            peer, _ = server.accept()
                            with peer:
                                peer.settimeout(3)
                                self.assertEqual(read_socket(peer, len(descriptor)), descriptor)
                                peer.sendall(frame(3, bytes(64))[:12])
                                dropped = time.monotonic()
                            server.settimeout(7)
                            try:
                                peer, _ = server.accept()
                            except TimeoutError:
                                self.fail(f"no reconnect within 7 seconds (exit {process.poll()})")
                            with peer:
                                peer.settimeout(1.5)
                                self.assertEqual(read_socket(peer, len(descriptor)), descriptor)
                                self.assertGreaterEqual(time.monotonic() - dropped, 4.99)
                                self.assertEqual(read_socket(peer, 4), bytes.fromhex("04000004"))
                                if mode == "stdin":
                                    process.stdin.write(bytes(64))
                                    process.stdin.flush()
                                    self.assertEqual(read_socket(peer, 68), frame(2, bytes(64)))
                            self.assertEqual(process.wait(timeout=3), 0, process.stderr.read())
                        finally:
                            if process.poll() is None:
                                process.kill()

    def test_softkey_init_and_fragmented_ping(self):
        nonce = b"peer\x00key"
        with self.connected("--softkey", KEY) as (peer, _):
            broadcast = b"\xff" * 4
            init = frame(3, next(reports(broadcast, 0x86, nonce)))
            peer.sendall(init[:2])
            peer.sendall(init[2:31])
            peer.sendall(init[31:])
            reply = read_socket(peer, 68)
            self.assertEqual(reply[:18], bytes.fromhex("020040ffffffff860011") + nonce)
            channel = reply[18:22]
            self.assertNotIn(channel, (bytes(4), broadcast))
            self.assertEqual(reply, frame(2, reply[3:-1]))

            payload = bytes(range(256)) * 4
            ping = [frame(3, report) for report in reports(channel, 0x81, payload)]
            peer.sendall(b"".join(ping[:-1]))
            self.assertFalse(select.select([peer], [], [], 0.05)[0])
            peer.sendall(ping[-1])
            for report in reports(channel, 0x81, payload):
                self.assertEqual(read_socket(peer, 68), frame(2, report))

    def test_missing_device(self):
        with tempfile.TemporaryDirectory() as folder:
            device = str(Path(folder) / "missing")
            result = subprocess.run([BRIDGE, "1", "--hidraw", device],
                                    capture_output=True, text=True, timeout=3)
        self.assertEqual(result.returncode, 1)
        self.assertIn(device, result.stderr)
        self.assertIn("No such file or directory", result.stderr)

    def test_enrol_and_sign_fresh_challenges(self):
        with tempfile.TemporaryDirectory() as folder:
            touch = Path(folder) / "touch"
            touch.touch()
            with self.connected("--softkey", KEY, "--touch-file", touch) as (peer, _):
                channel = exchange(peer, b"\xff" * 4, 0x86, b"new cred")[8:12]
                cbor = functools.partial(exchange, peer, channel, 0x90)
                self.assertTrue(cbor(b"\x04").startswith(bytes.fromhex("00a60181684649444f5f325f30")))
                client_hash = bytes(range(32))
                # Make a nonresident credential for example.test using ES256.
                make = bytes.fromhex("01a5015820") + client_hash + bytes.fromhex(
                    "02a16269646c6578616d706c652e7465737403a162696441750481"
                    "a263616c672664747970656a7075626c69632d6b6579"
                    "07a162726bf4")
                enrolled = cbor(make)
                self.assertEqual(enrolled[:13], bytes.fromhex("00a301667061636b6564025894"))
                auth = enrolled[13:161]
                rp_hash = hashlib.sha256(b"example.test").digest()
                self.assertEqual(auth[:37], rp_hash + bytes.fromhex("4100000000"))
                self.assertEqual(auth[53:55], b"\x00\x10")
                credential = auth[55:71]
                self.assertEqual(auth[71:80], bytes.fromhex("a50102032620012158"))
                self.assertEqual(auth[80], 32)
                self.assertEqual(auth[113:116], bytes.fromhex("225820"))
                key = ec.EllipticCurvePublicNumbers(
                    int.from_bytes(auth[81:113], "big"),
                    int.from_bytes(auth[116:148], "big"), ec.SECP256R1()).public_key()
                attestation = enrolled[161:]
                self.assertEqual(attestation[:12], bytes.fromhex("03a263616c67266373696758"))
                self.assertEqual(attestation[12], len(attestation[13:]))
                key.verify(attestation[13:], auth + client_hash, ec.ECDSA(hashes.SHA256()))

                def assertion(challenge, credential_id=credential):
                    return cbor(bytes.fromhex("02a3016c6578616d706c652e74657374025820")
                                + challenge + bytes.fromhex("0381a262696450") + credential_id
                                + bytes.fromhex("64747970656a7075626c69632d6b6579"))

                self.assertEqual(assertion(client_hash, bytes(16)), b"\x2e")
                touch.unlink()
                self.assertEqual(assertion(client_hash), b"\x27")
                touch.touch()
                for counter in (1, 2):
                    challenge = bytes([counter]) * 32
                    answer = assertion(challenge)
                    credential_map = bytes.fromhex("00a301a262696450") + credential + bytes.fromhex(
                        "64747970656a7075626c69632d6b6579025825")
                    self.assertTrue(answer.startswith(credential_map))
                    data = answer[len(credential_map):len(credential_map) + 37]
                    self.assertEqual(data, rp_hash + b"\x01" + counter.to_bytes(4, "big"))
                    signature_item = answer[len(credential_map) + 37:]
                    self.assertEqual(signature_item[:2], b"\x03\x58")
                    signature = signature_item[3:]
                    self.assertEqual(signature_item[2], len(signature))
                    key.verify(signature, data + challenge, ec.ECDSA(hashes.SHA256()))
                    with self.assertRaises(InvalidSignature):
                        key.verify(signature, data + client_hash, ec.ECDSA(hashes.SHA256()))

    def test_raw_report_id_fixture(self):
        master, slave = pty.openpty()
        try:
            tty.setraw(slave)
            with self.connected("--hidraw", os.ttyname(slave)) as (peer, _):
                outgoing = bytes(range(1, 65))
                incoming = bytes(range(65, 129))
                output_frame = frame(3, outgoing)
                peer.sendall(output_frame[:8])
                # Raw input can arrive while a link frame is still incomplete.
                os.write(master, incoming)
                self.assertEqual(read_socket(peer, 68), frame(2, incoming))
                peer.sendall(output_frame[8:])
                actual = bytearray()
                while len(actual) < 65:
                    self.assertTrue(select.select([master], [], [], 3)[0])
                    actual.extend(os.read(master, 65 - len(actual)))
                self.assertEqual(actual, b"\0" + outgoing)
        finally:
            os.close(master)
            os.close(slave)


if __name__ == "__main__":
    unittest.main(verbosity=2)
