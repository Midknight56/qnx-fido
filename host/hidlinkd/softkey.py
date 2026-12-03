# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Software security key for 64 byte CTAP HID reports."""

import argparse
import hashlib
import os
from pathlib import Path
import secrets
import struct
import sys
from time import monotonic_ns

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec

from cbor import decode, encode


BROADCAST = 0xFFFFFFFF
INIT = 0x86
PING = 0x81
CBOR = 0x90
CANCEL = 0x91
ERROR = 0xBF
REPORT_SIZE = 64
FIRST_DATA = 57
NEXT_DATA = 59
MAX_DATA = FIRST_DATA + 128 * NEXT_DATA
AAGUID = bytes.fromhex("0b6c31770db746919ccdc957e9d9385f")
ES256 = {"type": "public-key", "alg": -7}


class CommandError(Exception):
    pass


def required(request, key, kind):
    if key not in request:
        raise CommandError(0x14)  # Missing parameter.
    value = request[key]
    if type(value) is not kind:
        raise CommandError(0x11)  # Unexpected CBOR type.
    return value


def sign(key, auth_data, client_hash):
    return key.sign(auth_data + client_hash, ec.ECDSA(hashes.SHA256()))


class Credential:
    def __init__(self, rp_id):
        self.rp_id = rp_id
        self.key = ec.generate_private_key(ec.SECP256R1())
        self.counter = 0

    def auth_data(self, flags):
        return hashlib.sha256(self.rp_id.encode()).digest() + struct.pack(">BI", flags, self.counter)

    def public_key(self):
        point = self.key.public_key().public_numbers()
        return {1: 2, 3: -7, -1: 1,
                -2: point.x.to_bytes(32, "big"), -3: point.y.to_bytes(32, "big")}


def reports(channel, command, data):
    first = struct.pack(">IBH", channel, command, len(data)) + data[:FIRST_DATA]
    result = [first.ljust(REPORT_SIZE, b"\0")]
    for sequence, start in enumerate(range(FIRST_DATA, len(data), NEXT_DATA)):
        frame = struct.pack(">IB", channel, sequence) + data[start:start + NEXT_DATA]
        result.append(frame.ljust(REPORT_SIZE, b"\0"))
    return result


class SoftKey:
    def __init__(self, touch_file=None, *, touch_log=None):
        self.next_channel = 1
        self.pending = None
        self.credentials = {}
        self.touch_file = touch_file
        self.touch_log = touch_log

    def check_options(self, request, field, *, enrolling=False):
        options = required(request, field, dict) if field in request else {}
        if any(type(value) is not bool for value in options.values()):
            raise CommandError(0x11)
        if options.get("uv") or options.get("rk"):
            raise CommandError(0x2b)  # Unsupported option.
        up = options.get("up", True)
        if enrolling and not up:
            raise CommandError(0x2c)  # Invalid option.
        if up and self.touch_file is not None and not self.touch_file.is_file():
            raise CommandError(0x27)  # Operation denied.
        return up

    def matching_credential(self, items, rp_id):
        for item in items:
            if type(item) is not dict:
                raise CommandError(0x11)
            if required(item, "type", str) != "public-key":
                continue
            credential_id = required(item, "id", bytes)
            credential = self.credentials.get(credential_id)
            if credential is not None and credential.rp_id == rp_id:
                return credential_id, credential
        return None

    def make_credential(self, request):
        client_hash = required(request, 1, bytes)
        rp_id = required(required(request, 2, dict), "id", str)
        user_id = required(required(request, 3, dict), "id", bytes)
        algorithms = required(request, 4, list)
        if not rp_id or len(client_hash) != 32 or not 0 < len(user_id) <= 64:
            raise CommandError(0x02)
        if not any(isinstance(item, dict) and all(item.get(k) == v for k, v in ES256.items())
                   for item in algorithms):
            raise CommandError(0x26)  # Unsupported algorithm.
        if 8 in request:
            raise CommandError(0x2b)  # PIN authentication is unsupported.
        self.check_options(request, 7, enrolling=True)
        if 5 in request and self.matching_credential(required(request, 5, list), rp_id):
            raise CommandError(0x19)  # Credential excluded.
        if len(self.credentials) >= 64:
            raise CommandError(0x28)  # Key store full.
        credential_id = secrets.token_bytes(16)
        while credential_id in self.credentials:
            credential_id = secrets.token_bytes(16)
        credential = Credential(rp_id)
        data = (credential.auth_data(0x41) + AAGUID + struct.pack(">H", len(credential_id)) +
                credential_id + encode(credential.public_key()))
        signature = sign(credential.key, data, client_hash)
        self.credentials[credential_id] = credential
        return {1: "packed", 2: data, 3: {"alg": -7, "sig": signature}}

    def get_assertion(self, request):
        rp_id = required(request, 1, str)
        client_hash = required(request, 2, bytes)
        if not rp_id or len(client_hash) != 32:
            raise CommandError(0x02)
        if 6 in request:
            raise CommandError(0x2b)
        allow = required(request, 3, list) if 3 in request else []
        match = self.matching_credential(allow, rp_id)
        if match is None:
            raise CommandError(0x2e)  # No credentials.
        up = self.check_options(request, 5)
        credential_id, credential = match
        if credential.counter == 0xffffffff:
            raise CommandError(0x27)
        if up and self.touch_log is not None:
            touched = monotonic_ns()
            with self.touch_log.open("a", encoding="ascii") as log:
                log.write(f"{touched}\n")
        credential.counter += 1
        data = credential.auth_data(int(up))
        return {1: {"type": "public-key", "id": credential_id},
                2: data, 3: sign(credential.key, data, client_hash)}

    def cbor_command(self, data):
        if not data:
            return b"\x03"
        command = data[0]
        if command == 4:
            if len(data) != 1:
                return b"\x03"
            return b"\0" + encode({
                1: ["FIDO_2_0"], 3: AAGUID, 4: {"rk": False, "up": True},
                5: MAX_DATA, 9: ["usb"], 10: [ES256],
            })
        if command not in (1, 2):
            return b"\x01"
        try:
            request = decode(data[1:])
        except ValueError:
            return b"\x12"  # Invalid CBOR.
        if type(request) is not dict:
            return b"\x11"
        handler = self.make_credential if command == 1 else self.get_assertion
        try:
            return b"\0" + encode(handler(request))
        except CommandError as error:
            return bytes(error.args)

    def reply(self, channel, code, data):
        return reports(channel, code, self.cbor_command(data) if code == CBOR else data)

    def receive(self, report):
        """Accept one report and return the response reports when ready."""
        if len(report) != REPORT_SIZE:
            raise ValueError("expected a 64 byte report")
        channel, code = struct.unpack_from(">IB", report)
        allocated = 0 < channel < self.next_channel
        if channel != BROADCAST and not allocated:
            return reports(channel, ERROR, b"\x0b")  # Invalid channel.

        if code == INIT:
            if report[5:7] != b"\x00\x08":
                return reports(channel, ERROR, b"\x03")  # Invalid length.
            if channel == BROADCAST:
                if self.next_channel == BROADCAST:
                    return reports(channel, ERROR, b"\x06")  # Channel busy.
                assigned = self.next_channel
                self.next_channel += 1
            else:
                assigned = channel
                if self.pending is not None and self.pending[0] == channel:
                    self.pending = None
            # Interface 2, version 0.1.0, CBOR support, no MSG support.
            data = report[7:15] + struct.pack(">IBBBBB", assigned, 2, 0, 1, 0, 0x0c)
            return reports(channel, INIT, data)

        if channel == BROADCAST:
            return reports(channel, ERROR, b"\x0b")
        if code == CANCEL:
            if report[5:7] != b"\0\0":
                return reports(channel, ERROR, b"\x03")
            if self.pending is not None and self.pending[0] == channel:
                self.pending = None
            return []
        if code & 0x80:
            if self.pending is not None:
                return reports(channel, ERROR, b"\x06")
            if code not in (PING, CBOR):
                return reports(channel, ERROR, b"\x01")  # Invalid command.
            length = struct.unpack_from(">H", report, 5)[0]
            if length > MAX_DATA:
                return reports(channel, ERROR, b"\x03")
            if length <= FIRST_DATA:
                return self.reply(channel, code, report[7:7 + length])
            self.pending = (channel, code, length, 0, bytearray(report[7:]))
            return []

        if self.pending is None or self.pending[0] != channel:
            return []
        _, command, length, expected, data = self.pending
        if code != expected:
            self.pending = None
            return reports(channel, ERROR, b"\x04")  # Invalid sequence.
        data.extend(report[5:5 + min(length - len(data), NEXT_DATA)])
        if len(data) < length:
            self.pending = (channel, command, length, expected + 1, data)
            return []
        self.pending = None
        return self.reply(channel, command, data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--touch-file", type=Path)
    touch_log = os.environ.get("KEYGATE_TOUCH_LOG")
    key = SoftKey(parser.parse_args().touch_file, touch_log=Path(touch_log) if touch_log else None)
    while report := sys.stdin.buffer.read(REPORT_SIZE):
        if len(report) != REPORT_SIZE:
            sys.exit("truncated software key report")
        try:
            replies = key.receive(report)
            if replies:
                sys.stdout.buffer.write(b"".join(replies))
                sys.stdout.buffer.flush()
        except BrokenPipeError:
            return


if __name__ == "__main__":
    main()
