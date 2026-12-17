from __future__ import annotations

import re
import struct
from dataclasses import dataclass
from typing import Any


MAGIC = b"\xA5\x5A"
HEADER_LEN = 8
CRC_LEN = 2
FRAME_WAVE_DATA = 0x03
WAVE_PAYLOAD_FIXED_LEN = 36
WAVE_CHANNEL_COUNT = 4
WAVE_SAMPLE_BYTES = 3
DEFAULT_MAX_PAYLOAD_LEN = 4096
CAPTURE_WAIT_MIN_MS = 100
CAPTURE_WAIT_MAX_MS = 0xFFFFFFFF
_SEGMENT_TV_TAG = 0x5456
_SEGMENT_TV_PATTERN = re.compile(
    r"SEGTV S=([0-9A-F]{8}) W=([0-9A-F]{8}) V=([0-9A-F]{4}) "
    r"T=([0-9A-F]{4}) F=([0-9A-F]{4}) MS=([0-9A-F]{8}) C=([0-9A-F]{4})"
)


def build_capture_command(wait_ms: int) -> bytes:
    if isinstance(wait_ms, bool) or not isinstance(wait_ms, int):
        raise TypeError("capture wait must be an integer number of milliseconds")
    if not CAPTURE_WAIT_MIN_MS <= wait_ms <= CAPTURE_WAIT_MAX_MS:
        raise ValueError(
            f"capture wait must be between {CAPTURE_WAIT_MIN_MS} and "
            f"{CAPTURE_WAIT_MAX_MS} ms"
        )
    return f"CAPT{wait_ms:08X}".encode("ascii")


@dataclass(frozen=True)
class ParseEvent:
    kind: str
    text: str = ""
    meta: dict[str, int] | None = None
    channels: list[list[int]] | None = None
    payload: bytes | None = None
    segment_tv: SegmentTelemetry | None = None


def crc16_ccitt(data: bytes, init: int = 0xFFFF) -> int:
    crc = init
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


@dataclass(frozen=True)
class SegmentTelemetry:
    seg_idx: int
    wave_id: int
    battery_mv: int
    temperature_raw: int
    flags: int
    attempt_ms: int

    def __post_init__(self) -> None:
        if not (
            0 <= self.seg_idx <= 0xFFFFFFFF
            and 0 <= self.wave_id <= 0xFFFFFFFF
            and 0 <= self.battery_mv <= 0xFFFF
            and 0 <= self.temperature_raw <= 4095
            and self.flags in (0, 1)
            and 0 <= self.attempt_ms <= 0xFFFFFFFF
            and (self.valid or (self.battery_mv == 0 and self.temperature_raw == 0))
        ):
            raise ValueError("Invalid segment telemetry fields")

    @property
    def valid(self) -> bool:
        return self.flags == 1

    @property
    def key(self) -> tuple[int, int]:
        return self.seg_idx, self.wave_id

    @property
    def crc(self) -> int:
        words = struct.pack(
            ">10H",
            self.seg_idx & 0xFFFF, self.seg_idx >> 16,
            self.wave_id & 0xFFFF, self.wave_id >> 16,
            _SEGMENT_TV_TAG, self.battery_mv, self.temperature_raw, self.flags,
            self.attempt_ms & 0xFFFF, self.attempt_ms >> 16,
        )
        return crc16_ccitt(words)


def parse_segment_tv_line(line: str) -> SegmentTelemetry | None:
    match = _SEGMENT_TV_PATTERN.fullmatch(line)
    if match is None:
        return None
    *fields, received_crc = (int(value, 16) for value in match.groups())
    try:
        reading = SegmentTelemetry(*fields)
    except ValueError:
        return None
    return reading if reading.crc == received_crc else None


def signed24_be(b0: int, b1: int, b2: int) -> int:
    value = (b0 << 16) | (b1 << 8) | b2
    if value & 0x800000:
        value -= 0x1000000
    return value


def parse_frame(frame: bytes) -> tuple[str, dict[str, int], Any]:
    if len(frame) < HEADER_LEN + CRC_LEN:
        raise ValueError("frame too short")
    if frame[:2] != MAGIC:
        raise ValueError("bad magic")

    version = frame[2]
    frame_type = frame[3]
    seq = struct.unpack_from(">H", frame, 4)[0]
    payload_len = struct.unpack_from(">H", frame, 6)[0]
    expected_len = HEADER_LEN + payload_len + CRC_LEN
    if len(frame) != expected_len:
        raise ValueError("frame length mismatch")

    recv_crc = struct.unpack_from(">H", frame, expected_len - CRC_LEN)[0]
    calc_crc = crc16_ccitt(frame[: expected_len - CRC_LEN])
    if recv_crc != calc_crc:
        raise ValueError(f"crc mismatch: recv=0x{recv_crc:04X} calc=0x{calc_crc:04X}")

    payload = frame[HEADER_LEN : HEADER_LEN + payload_len]
    if frame_type == 4 and version == 1:
        from .dual_data import parse_dual
        meta, raw = parse_dual(payload)
        return "dual", meta, raw
    if frame_type == FRAME_WAVE_DATA:
        meta, channels = parse_wave_payload(payload)
        meta["version"] = version
        meta["frame_type"] = frame_type
        meta["seq"] = seq
        return "wave", meta, channels

    return "unknown", {"version": version, "frame_type": frame_type, "seq": seq}, payload


def parse_wave_payload(payload: bytes) -> tuple[dict[str, int], list[list[int]]]:
    if len(payload) < WAVE_PAYLOAD_FIXED_LEN:
        raise ValueError("wave payload too short")

    (
        seg_idx,
        wave_id,
        packet_index,
        packet_count,
        total_words,
        total_points,
        sample_index,
        sample_count,
        channel_count,
        sample_bytes,
        data_crc,
        reserved,
    ) = struct.unpack_from(">IIIIIIIHBBHH", payload, 0)

    if channel_count != WAVE_CHANNEL_COUNT or sample_bytes != WAVE_SAMPLE_BYTES:
        raise ValueError(
            f"unsupported wave format: channels={channel_count} sample_bytes={sample_bytes}"
        )

    expected_len = WAVE_PAYLOAD_FIXED_LEN + sample_count * channel_count * sample_bytes
    if len(payload) != expected_len:
        raise ValueError(
            f"payload length mismatch: got={len(payload)} expected={expected_len}"
        )

    channels = [[] for _ in range(channel_count)]
    pos = WAVE_PAYLOAD_FIXED_LEN
    for _ in range(sample_count):
        for channel in range(channel_count):
            channels[channel].append(
                signed24_be(payload[pos], payload[pos + 1], payload[pos + 2])
            )
            pos += sample_bytes

    meta = {
        "seg_idx": seg_idx,
        "wave_id": wave_id,
        "packet_index": packet_index,
        "packet_count": packet_count,
        "total_words": total_words,
        "total_points": total_points,
        "sample_index": sample_index,
        "sample_count": sample_count,
        "channel_count": channel_count,
        "sample_bytes": sample_bytes,
        "data_crc": data_crc,
        "reserved": reserved,
    }
    return meta, channels


class StreamParser:
    """Streaming parser for mixed UTF-8 status text and A5 5A binary frames."""

    def __init__(self, max_payload_len: int = DEFAULT_MAX_PAYLOAD_LEN) -> None:
        self._buffer = bytearray()
        self._max_payload_len = max_payload_len

    def reset(self) -> None:
        self._buffer.clear()

    @property
    def buffered_bytes(self) -> int:
        """Unconsumed input prevents sending into an already expired RX window."""
        return len(self._buffer)

    def feed(self, data: bytes) -> list[ParseEvent]:
        if not data:
            return []

        self._buffer.extend(data)
        events: list[ParseEvent] = []

        while self._buffer:
            magic_pos = self._buffer.find(MAGIC)
            if magic_pos < 0:
                events.extend(self._drain_text_without_magic())
                break

            if magic_pos > 0:
                text = bytes(self._buffer[:magic_pos])
                del self._buffer[:magic_pos]
                events.extend(_text_events(text))
                continue

            if len(self._buffer) < HEADER_LEN:
                break

            payload_len = struct.unpack_from(">H", self._buffer, 6)[0]
            if payload_len > self._max_payload_len:
                events.append(
                    ParseEvent("error", text=f"Invalid payload length: {payload_len}")
                )
                del self._buffer[0]
                continue

            frame_len = HEADER_LEN + payload_len + CRC_LEN
            if len(self._buffer) < frame_len:
                break

            frame = bytes(self._buffer[:frame_len])
            try:
                kind, meta, payload = parse_frame(frame)
            except ValueError as exc:
                events.append(ParseEvent("error", text=str(exc)))
                self._discard_corrupt_frame_prefix()
                continue

            del self._buffer[:frame_len]
            if kind == "wave":
                events.append(ParseEvent("wave", meta=meta, channels=payload))
            else:
                events.append(ParseEvent(kind, meta=meta, payload=payload))

        return events

    def _drain_text_without_magic(self) -> list[ParseEvent]:
        if not self._buffer:
            return []

        keep = 1 if self._buffer[-1] == MAGIC[0] else 0
        scan_end = len(self._buffer) - keep
        if scan_end <= 0:
            return []

        text_part = self._buffer[:scan_end]
        last_lf = text_part.rfind(b"\n")
        last_cr = text_part.rfind(b"\r")
        line_end = max(last_lf, last_cr)
        if line_end < 0:
            return []

        text = bytes(self._buffer[: line_end + 1])
        del self._buffer[: line_end + 1]
        return _text_events(text)

    def _discard_corrupt_frame_prefix(self) -> None:
        del self._buffer[0]
        next_magic = self._buffer.find(MAGIC)
        if next_magic > 0:
            del self._buffer[:next_magic]
        elif next_magic < 0:
            keep = self._buffer[-1:] if self._buffer[-1:] == MAGIC[:1] else b""
            self._buffer.clear()
            self._buffer.extend(keep)


def parse_stat_line(line: str) -> dict[str, str]:
    result: dict[str, str] = {}
    parts = line.strip().split()
    if not parts or parts[0] != "STAT":
        return result
    for part in parts[1:]:
        if "=" in part:
            key, value = part.split("=", 1)
            result[key] = value
    return result


@dataclass(frozen=True)
class TemperatureVoltageReading:
    battery_mv: int
    temperature_raw: int
    flags: int

    @property
    def valid(self) -> bool:
        return bool(self.flags & 0x01)

    @property
    def updated(self) -> bool:
        return bool(self.flags & 0x02)


def parse_temperature_voltage_line(line: str) -> TemperatureVoltageReading | None:
    """Parse the short additive telemetry line; leave legacy text/wave frames alone."""
    match = re.fullmatch(r"TV V=([0-9]{1,5}) T=([0-9]{1,4}) F=([0-9A-Fa-f]{2})", line)
    if match is None:
        return None
    battery_mv, temperature_raw = int(match[1]), int(match[2])
    flags = int(match[3], 16)
    if battery_mv > 65535 or temperature_raw > 4095 or flags not in (0, 1, 3):
        return None
    return TemperatureVoltageReading(battery_mv, temperature_raw, flags)


def parse_hex_bytes(text: str) -> bytes:
    cleaned = re.sub(r"(?i)0x", "", text)
    tokens = re.findall(r"[0-9A-Fa-f]{1,2}", cleaned)
    compact = re.sub(r"[\s,;:_-]+", "", cleaned)

    if not tokens and compact:
        raise ValueError("no hex bytes found")
    if compact and len(compact) % 2:
        raise ValueError("hex input must contain complete bytes")

    if len(tokens) == 1 and compact and len(compact) > 2:
        tokens = [compact[i : i + 2] for i in range(0, len(compact), 2)]
    elif compact and "".join(tokens).lower() != compact.lower():
        raise ValueError("hex input contains invalid characters")

    values = []
    for token in tokens:
        value = int(token, 16)
        if value > 0xFF:
            raise ValueError(f"hex byte out of range: {token}")
        values.append(value)
    return bytes(values)


def _text_events(data: bytes) -> list[ParseEvent]:
    if not data:
        return []
    text = data.decode("utf-8", errors="replace")
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    parts = text.split("\n")
    events = []
    for index, part in enumerate(parts):
        if part == "SEGTV" or part.startswith("SEGTV "):
            reading = parse_segment_tv_line(part) if index < len(parts) - 1 else None
            if reading is None:
                events.append(ParseEvent("segment_tv_error", text="段温压报文格式或校验无效"))
            else:
                events.append(ParseEvent("segment_tv", segment_tv=reading))
        elif part:
            events.append(ParseEvent("text", text=part))
    return events
