from __future__ import annotations

import csv
import re
from collections import OrderedDict
from dataclasses import dataclass, field
from pathlib import Path

from .protocol import SegmentTelemetry


SegmentKey = tuple[int, int]


@dataclass
class WaveSegment:
    seg_idx: int
    wave_id: int
    packet_count: int
    total_words: int
    total_points: int
    data_crc: int
    x_values: list[int] = field(default_factory=list)
    channels: list[list[int]] = field(
        default_factory=lambda: [[], [], [], []]
    )
    received_packets: set[int] = field(default_factory=set)
    last_packet_index: int = -1
    segment_tv: SegmentTelemetry | None = None

    @property
    def key(self) -> SegmentKey:
        return self.seg_idx, self.wave_id

    @property
    def point_count(self) -> int:
        return len(self.x_values)

    @property
    def progress_text(self) -> str:
        return f"{len(self.received_packets)}/{self.packet_count}"

    @property
    def complete(self) -> bool:
        if self.packet_count <= 0:
            return False
        enough_packets = len(self.received_packets) >= self.packet_count
        enough_points = self.total_points <= 0 or self.point_count >= self.total_points
        return enough_packets and enough_points

    @property
    def status_text(self) -> str:
        return "\u5b8c\u6210" if self.complete else "\u4e0b\u8f7d\u4e2d"

    @property
    def display_name(self) -> str:
        return f"SEG {self.seg_idx} / WAVE {self.wave_id}"

    def append_packet(self, meta: dict, packet_channels: list[list[int]]) -> None:
        packet_index = int(meta.get("packet_index", 0))
        sample_index = int(meta.get("sample_index", self.point_count))
        sample_count = int(meta.get("sample_count", 0))
        self.packet_count = int(meta.get("packet_count", self.packet_count))
        self.total_words = int(meta.get("total_words", self.total_words))
        self.total_points = int(meta.get("total_points", self.total_points))
        self.data_crc = int(meta.get("data_crc", self.data_crc))
        self.last_packet_index = packet_index

        if packet_index in self.received_packets:
            return

        if sample_count <= 0 and packet_channels:
            sample_count = len(packet_channels[0])
        if sample_count <= 0:
            return

        self.received_packets.add(packet_index)
        self.x_values.extend(range(sample_index, sample_index + sample_count))
        for channel_index in range(4):
            if channel_index < len(packet_channels):
                self.channels[channel_index].extend(packet_channels[channel_index])


class SegmentStore:
    def __init__(self) -> None:
        self._segments: OrderedDict[SegmentKey, WaveSegment] = OrderedDict()

    def clear(self) -> None:
        self._segments.clear()

    def add_segment(self, segment: WaveSegment) -> None:
        self._segments[segment.key] = segment

    def append_packet(self, meta: dict, channels: list[list[int]]) -> WaveSegment:
        seg_idx = int(meta.get("seg_idx", 0))
        wave_id = int(meta.get("wave_id", 0))
        packet_index = int(meta.get("packet_index", 0))
        key = (seg_idx, wave_id)

        if key not in self._segments or packet_index == 0:
            reading = meta.get("segment_tv")
            if not (packet_index == 0 and isinstance(reading, SegmentTelemetry)
                    and reading.key == key):
                reading = None
            self._segments[key] = WaveSegment(
                seg_idx=seg_idx,
                wave_id=wave_id,
                packet_count=int(meta.get("packet_count", 0)),
                total_words=int(meta.get("total_words", 0)),
                total_points=int(meta.get("total_points", 0)),
                data_crc=int(meta.get("data_crc", 0)),
                segment_tv=reading,
            )

        segment = self._segments[key]
        segment.append_packet(meta, channels)
        return segment

    def segments(self) -> list[WaveSegment]:
        return list(self._segments.values())

    def get(self, key: SegmentKey) -> WaveSegment | None:
        return self._segments.get(key)

    def save_csv(self, segment: WaveSegment, folder: str | Path) -> Path:
        output_dir = Path(folder)
        output_dir.mkdir(parents=True, exist_ok=True)
        output_path = output_dir / _segment_filename(segment)

        with output_path.open("w", newline="", encoding="utf-8-sig") as file:
            writer = csv.writer(file)
            writer.writerow(["seg_idx", segment.seg_idx])
            writer.writerow(["wave_id", segment.wave_id])
            writer.writerow(["packet_progress", segment.progress_text])
            writer.writerow(["total_points", segment.total_points])
            writer.writerow(["saved_points", segment.point_count])
            writer.writerow(["data_crc", f"0x{segment.data_crc:04X}"])
            reading = segment.segment_tv
            if reading is not None and reading.key == segment.key:
                writer.writerow(["seg_tv_battery_mv", reading.battery_mv])
                writer.writerow(["seg_tv_temperature_raw", reading.temperature_raw])
                writer.writerow(["seg_tv_flags", reading.flags])
                writer.writerow(["seg_tv_attempt_ms", reading.attempt_ms])
                writer.writerow(["seg_tv_crc", f"0x{reading.crc:04X}"])
            writer.writerow([])
            writer.writerow(["sample_index", "CH1", "CH2", "CH3", "CH4"])
            for row_index, sample_index in enumerate(segment.x_values):
                writer.writerow(
                    [
                        sample_index,
                        segment.channels[0][row_index],
                        segment.channels[1][row_index],
                        segment.channels[2][row_index],
                        segment.channels[3][row_index],
                    ]
                )

        return output_path


def merge_segments(segments: list[WaveSegment]) -> tuple[list[int], list[list[int]]]:
    x_values: list[int] = []
    channels: list[list[int]] = [[], [], [], []]
    next_x = 0

    for segment in segments:
        count = segment.point_count
        x_values.extend(range(next_x, next_x + count))
        next_x += count
        for channel_index in range(4):
            channels[channel_index].extend(segment.channels[channel_index])

    return x_values, channels


def _segment_filename(segment: WaveSegment) -> str:
    name = f"seg_{segment.seg_idx:08d}_wave_{segment.wave_id:08d}.csv"
    return re.sub(r"[^A-Za-z0-9_.-]", "_", name)


def _load_segment_tv(meta: dict[str, str], key: SegmentKey) -> SegmentTelemetry | None:
    try:
        reading = SegmentTelemetry(
            *key,
            int(meta["seg_tv_battery_mv"]),
            int(meta["seg_tv_temperature_raw"]),
            int(meta["seg_tv_flags"]),
            int(meta["seg_tv_attempt_ms"]),
        )
        expected_crc = int(meta["seg_tv_crc"], 16)
    except (KeyError, ValueError):
        return None
    return reading if reading.crc == expected_crc else None


def load_csv_file(path: Path) -> WaveSegment:
    with path.open(newline="", encoding="utf-8-sig") as f:
        reader = csv.reader(f)
        meta: dict[str, str] = {}
        for row in reader:
            if not row:
                continue
            if row[0] == "sample_index":
                break
            if len(row) >= 2:
                meta[row[0].strip()] = row[1].strip()

        seg_idx = int(meta.get("seg_idx", 0))
        wave_id = int(meta.get("wave_id", 0))
        total_points = int(meta.get("total_points", 0))
        crc_str = meta.get("data_crc", "0x0000")
        data_crc = int(crc_str, 16)
        progress = meta.get("packet_progress", "1/1")
        try:
            done_str, total_str = progress.split("/")
            packet_count = max(1, int(total_str))
        except (ValueError, AttributeError):
            packet_count = 1

        x_values: list[int] = []
        channels: list[list[int]] = [[], [], [], []]
        for row in reader:
            if len(row) < 5:
                continue
            try:
                x_values.append(int(row[0]))
                for ch in range(4):
                    channels[ch].append(int(row[ch + 1]))
            except ValueError:
                continue

    segment = WaveSegment(
        seg_idx=seg_idx,
        wave_id=wave_id,
        packet_count=packet_count,
        total_words=0,
        total_points=total_points if total_points > 0 else len(x_values),
        data_crc=data_crc,
        x_values=x_values,
        channels=channels,
        segment_tv=_load_segment_tv(meta, (seg_idx, wave_id)),
    )
    for i in range(packet_count):
        segment.received_packets.add(i)
    return segment
