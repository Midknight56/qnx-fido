import struct
import unittest

from softkey import SoftKey


def packet(data):
    return data.ljust(64, b"\0")


def request_init(key, nonce):
    request = packet(bytes.fromhex("ffffffff860008") + nonce)
    replies = key.receive(request)
    return request, replies


class SoftKeyTest(unittest.TestCase):
    def setUp(self):
        self.key = SoftKey()

    def channel(self, nonce):
        _, replies = request_init(self.key, nonce)
        self.assertEqual(len(replies), 1)
        return replies[0][15:19]

    def test_init_echoes_nonce_and_allocates_channel(self):
        nonce = bytes.fromhex("0011223344556677")
        request, replies = request_init(self.key, nonce)
        self.assertEqual(len(replies), 1)
        reply = replies[0]
        self.assertEqual(len(reply), 64)
        self.assertEqual(reply[:7], bytes.fromhex("ffffffff860011"))
        self.assertEqual(reply[7:15], nonce)
        channel = reply[15:19]
        self.assertNotIn(channel, (bytes(4), bytes.fromhex("ffffffff")))
        self.assertEqual(reply[19], 2)
        self.assertNotEqual(self.channel(b"next cid"), channel)
        print(f"INIT request: {request.hex()}")
        print(f"INIT answer:  {reply.hex()}")
        print(f"PASS INIT: nonce {nonce.hex()} matches, channel 0x{channel.hex()}")

    def test_ping_echoes_1024_bytes(self):
        channel = self.channel(b"ping cid")
        payload = bytes(range(256)) * 4
        requests = [packet(channel + struct.pack(">BH", 0x81, 1024) + payload[:57])]
        for seq, start in enumerate(range(57, len(payload), 59)):
            requests.append(packet(channel + bytes([seq]) + payload[start:start + 59]))

        for request in requests[:-1]:
            self.assertEqual(self.key.receive(request), [])
        replies = self.key.receive(requests[-1])
        self.assertEqual(len(replies), 18)
        self.assertTrue(all(len(reply) == 64 for reply in replies))
        self.assertEqual(replies[0][:7], channel + bytes.fromhex("810400"))
        for seq, reply in enumerate(replies[1:]):
            self.assertEqual(reply[:5], channel + bytes([seq]))
        echoed = replies[0][7:] + b"".join(reply[5:] for reply in replies[1:])
        self.assertEqual(echoed[:1024], payload)
        self.assertEqual(echoed[1024:], bytes(36))
        print("PASS PING: 1024 bytes match across 18 packets in each direction")

    def test_ping_rejects_wrong_sequence_and_recovers(self):
        channel = self.channel(b"test cid")
        start = packet(channel + bytes.fromhex("81003a") + bytes(57))
        self.assertEqual(self.key.receive(start), [])
        wrong = packet(channel + bytes.fromhex("01aa"))
        error = packet(channel + bytes.fromhex("bf000104"))
        self.assertEqual(self.key.receive(wrong), [error])

        retry = packet(channel + bytes.fromhex("810001bb"))
        self.assertEqual(self.key.receive(retry), [retry])


if __name__ == "__main__":
    unittest.main()
