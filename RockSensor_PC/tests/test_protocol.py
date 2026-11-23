import struct
import unittest

from upper_pc.protocol import (
    CAPTURE_WAIT_MAX_MS,
    HEADER_LEN,
    MAGIC,
    SegmentTelemetry,
    StreamParser,
    build_capture_command,
    crc16_ccitt,
    parse_frame,
    parse_hex_bytes,
    parse_segment_tv_line,
    signed24_be,
)


def _signed24_bytes(value: int) -> bytes:
    if value < 0:
        value += 0x1000000
    return bytes([(value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF])


def _build_wave_frame(samples, seq=0xC000):
    sample_count = len(samples)
    payload = struct.pack(
        ">IIIIIIIHBBHH",
        1,
        2,
        0,
        1,
        sample_count * 12,
        sample_count,
        0,
        sample_count,
        4,
        3,
        0x1234,
        0,
    )
    for sample in samples:
        for value in sample:
            payload += _signed24_bytes(value)

    header = MAGIC + bytes([1, 3]) + struct.pack(">HH", seq, len(payload))
    frame_without_crc = header + payload
    return frame_without_crc + struct.pack(">H", crc16_ccitt(frame_without_crc))


class ProtocolTests(unittest.TestCase):
    def test_build_capture_command(self):
        self.assertEqual(build_capture_command(100), b"CAPT00000064")
        self.assertEqual(build_capture_command(500), b"CAPT000001F4")
        self.assertEqual(
            build_capture_command(CAPTURE_WAIT_MAX_MS), b"CAPTFFFFFFFF"
        )

    def test_build_capture_command_rejects_out_of_range(self):
        with self.assertRaises(ValueError):
            build_capture_command(99)
        with self.assertRaises(ValueError):
            build_capture_command(CAPTURE_WAIT_MAX_MS + 1)
        with self.assertRaises(TypeError):
            build_capture_command("100")

    def test_signed24_be(self):
        self.assertEqual(signed24_be(0x00, 0x00, 0x01), 1)
        self.assertEqual(signed24_be(0x7F, 0xFF, 0xFF), 8388607)
        self.assertEqual(signed24_be(0x80, 0x00, 0x00), -8388608)
        self.assertEqual(signed24_be(0xFF, 0xFF, 0xFF), -1)

    def test_parse_wave_frame(self):
        frame = _build_wave_frame([[1, -1, 8388607, -8388608]])
        kind, meta, channels = parse_frame(frame)
        self.assertEqual(kind, "wave")
        self.assertEqual(meta["seq"], 0xC000)
        self.assertEqual(meta["sample_count"], 1)
        self.assertEqual(channels, [[1], [-1], [8388607], [-8388608]])
        self.assertEqual(len(frame), HEADER_LEN + 36 + 12 + 2)

    def test_stream_parser_mixed_text_and_split_frame(self):
        frame = _build_wave_frame([[10, 20, 30, 40], [-10, -20, -30, -40]])
        parser = StreamParser()

        events = parser.feed(b"READY\r\nACK PLAY\r\n" + frame[:5])
        self.assertEqual([event.kind for event in events], ["text", "text"])
        self.assertEqual(events[0].text, "READY")
        self.assertEqual(events[1].text, "ACK PLAY")

        events = parser.feed(frame[5:] + b"ACK PLAY DONE\r\n")
        self.assertEqual([event.kind for event in events], ["wave", "text"])
        self.assertEqual(events[0].channels[0], [10, -10])
        self.assertEqual(events[1].text, "ACK PLAY DONE")

    def test_stream_parser_crc_error_resync(self):
        good = _build_wave_frame([[1, 2, 3, 4]])
        bad = bytearray(good)
        bad[-1] ^= 0x01

        events = StreamParser().feed(bytes(bad) + good)
        self.assertEqual(events[0].kind, "error")
        self.assertEqual(events[1].kind, "wave")

    def test_segment_tv_uses_low_word_first_and_big_endian_crc(self):
        line = "SEGTV S=12345678 W=9ABCDEF0 V=52EE T=052B F=0001 MS=10203039 C=B431"
        reading = parse_segment_tv_line(line)
        self.assertEqual(
            reading, SegmentTelemetry(0x12345678, 0x9ABCDEF0, 21230, 1323, 1, 0x10203039)
        )
        self.assertTrue(reading.valid)
        for invalid in (
            line.replace("B431", "B430"),
            line.replace("52EE", "52ee"),
            line.replace("S=12345678", "S=345678"),
            line.replace("W=9ABCDEF0", "W=9ABCDEF1"),
            line + " ",
        ):
            with self.subTest(invalid=invalid):
                self.assertIsNone(parse_segment_tv_line(invalid))

    def test_segment_tv_malformed_text_keeps_following_wave_parseable(self):
        frame = _build_wave_frame([[1, 2, 3, 4]])
        line = b"SEGTV S=12345678 W=9ABCDEF0 V=52EE T=052B F=0001 MS=10203039 C=B431"
        for invalid in (line, line.replace(b"B431", b"0000") + b"\r\n"):
            with self.subTest(invalid=invalid):
                events = StreamParser().feed(invalid + frame)
                self.assertEqual([e.kind for e in events], ["segment_tv_error", "wave"])

    def test_parse_hex_bytes(self):
        self.assertEqual(parse_hex_bytes("43 41 50 53"), b"CAPS")
        self.assertEqual(parse_hex_bytes("43415053"), b"CAPS")
        self.assertEqual(parse_hex_bytes("0x43,0x41,0x50,0x53"), b"CAPS")


if __name__ == "__main__":
    unittest.main()
