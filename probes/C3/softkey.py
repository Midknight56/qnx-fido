"""Host probe for INIT and PING on 64 byte CTAP HID reports."""

import struct


BROADCAST = 0xFFFFFFFF
INIT = 0x86
PING = 0x81
ERROR = 0xBF
REPORT_SIZE = 64
FIRST_DATA = 57
NEXT_DATA = 59
MAX_DATA = FIRST_DATA + 128 * NEXT_DATA


def reports(channel, command, data):
    first = struct.pack(">IBH", channel, command, len(data)) + data[:FIRST_DATA]
    result = [first.ljust(REPORT_SIZE, b"\0")]
    for sequence, start in enumerate(range(FIRST_DATA, len(data), NEXT_DATA)):
        frame = struct.pack(">IB", channel, sequence) + data[start:start + NEXT_DATA]
        result.append(frame.ljust(REPORT_SIZE, b"\0"))
    return result


class SoftKey:
    def __init__(self):
        self.next_channel = 1
        self.pending = None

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
            # Interface 2, version 0.1.0, no MSG support.
            data = report[7:15] + struct.pack(">IBBBBB", assigned, 2, 0, 1, 0, 8)
            return reports(channel, INIT, data)

        if channel == BROADCAST:
            return reports(channel, ERROR, b"\x0b")
        if code & 0x80:
            if self.pending is not None:
                return reports(channel, ERROR, b"\x06")
            if code != PING:
                return reports(channel, ERROR, b"\x01")  # Invalid command.
            length = struct.unpack_from(">H", report, 5)[0]
            if length > MAX_DATA:
                return reports(channel, ERROR, b"\x03")
            if length <= FIRST_DATA:
                return reports(channel, PING, report[7:7 + length])
            self.pending = (channel, length, 0, bytearray(report[7:]))
            return []

        if self.pending is None or self.pending[0] != channel:
            return []
        _, length, expected, data = self.pending
        if code != expected:
            self.pending = None
            return reports(channel, ERROR, b"\x04")  # Invalid sequence.
        data.extend(report[5:5 + min(length - len(data), NEXT_DATA)])
        if len(data) < length:
            self.pending = (channel, length, expected + 1, data)
            return []
        self.pending = None
        return reports(channel, PING, data)
