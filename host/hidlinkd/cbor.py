# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Definite length CBOR values used by the software security key."""


def header(kind, size):
    for marker, width in ((24, 1), (25, 2), (26, 4), (27, 8)):
        if size < 24:
            return bytes([kind | size])
        if size < 1 << (8 * width):
            return bytes([kind | marker]) + size.to_bytes(width, "big")
    raise ValueError("CBOR integer out of range")


def encode(value):
    if type(value) is bool:
        return b"\xf5" if value else b"\xf4"
    if type(value) is int:
        return header(0, value) if value >= 0 else header(0x20, -1 - value)
    if type(value) is bytes:
        return header(0x40, len(value)) + value
    if type(value) is str:
        data = value.encode()
        return header(0x60, len(data)) + data
    if type(value) is list:
        return header(0x80, len(value)) + b"".join(map(encode, value))
    if type(value) is dict:
        items = [(encode(key), item) for key, item in value.items()]
        items.sort(key=lambda pair: (pair[0][0] >> 5, len(pair[0]), pair[0]))
        return header(0xa0, len(items)) + b"".join(key + encode(item) for key, item in items)
    raise ValueError("unsupported CBOR value")


def decode(data):
    offset = 0

    def take(size):
        nonlocal offset
        if offset + size > len(data):
            raise ValueError("truncated CBOR")
        part = data[offset:offset + size]
        offset += size
        return part

    def item(depth):
        if depth > 8:
            raise ValueError("CBOR nesting too deep")
        tag = take(1)[0]
        if tag in (0xf4, 0xf5):
            return tag == 0xf5
        kind, size = tag >> 5, tag & 31
        if 24 <= size <= 27:
            size = int.from_bytes(take(1 << (size - 24)), "big")
        elif size > 27:
            raise ValueError("unsupported CBOR size")
        if kind == 0:
            return size
        if kind == 1:
            return -1 - size
        if kind == 2:
            return bytes(take(size))
        if kind == 3:
            return take(size).decode()
        if kind == 4:
            return [item(depth + 1) for _ in range(size)]
        if kind == 5:
            result = {}
            for _ in range(size):
                key = item(depth + 1)
                if type(key) not in (int, str) or key in result:
                    raise ValueError("invalid CBOR map key")
                result[key] = item(depth + 1)
            return result
        raise ValueError("unsupported CBOR type")

    result = item(0)
    if offset != len(data):
        raise ValueError("trailing CBOR data")
    return result
