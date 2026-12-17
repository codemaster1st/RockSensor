"""Complete paired bursts. Never join on a local NAND index or PC arrival time."""
from __future__ import annotations

import csv
import math
import struct
from binascii import crc_hqx
from dataclasses import dataclass
from pathlib import Path

import numpy as np

RATE = 90_000_000 / 2048
POINTS = 1000
HEADER = struct.Struct(">11I10H")
FIELDS = ("run", "seq", "seg3", "wave3", "seg2", "wave2", "first3", "span3",
          "first2", "span2", "wait_ms", "packet", "packets", "start", "samples",
          "crc3", "crc2", "tv_valid", "pwr_mv", "temp_raw", "points")
KEYS = FIELDS[:11] + FIELDS[15:]
LABELS = ["sample_index"] + [f"V{b}_CH{ch}" for b in (3, 2) for ch in range(1, 5)]


def parse_dual(payload: bytes):
    if len(payload) < HEADER.size:
        raise ValueError("双板包头缺失")
    meta = dict(zip(FIELDS, HEADER.unpack_from(payload)))
    k = meta["packet"]
    if (not meta["run"] or not meta["wave2"] or not meta["wave3"]
            or meta["points"] != POINTS or k >= 63 or meta["packets"] != 63
            or meta["start"] != 16*k or meta["samples"] != min(16, POINTS-16*k)
            or len(payload) != HEADER.size + meta["samples"]*24
            or meta["tv_valid"] not in (0, 1) or meta["temp_raw"] > 4095
            or min(meta["seg2"], meta["seg3"]) < meta["seq"]
            or (meta["seg2"] ^ meta["seq"]) & 1 or (meta["seg3"] ^ meta["seq"]) & 1):
        raise ValueError("双板帧身份或点数不符")
    return meta, payload[HEADER.size:]


def _pack(data):
    return (data.astype(">i4").view(np.uint8).reshape(POINTS, 8, 4)[:, :, 1:]).tobytes()


def _check(meta, raw):
    if len(raw) != POINTS * 24:
        raise ValueError("段长度不符")
    buf = np.frombuffer(raw, np.uint8).reshape(POINTS, 24)
    for board, cols in ((3, slice(0, 12)), (2, slice(12, 24))):
        if crc_hqx(buf[:, cols].tobytes(), 0xFFFF) != meta[f"crc{board}"]:
            raise ValueError(f"V{board} 波形整段 CRC 失败")


@dataclass
class DualSegment:
    meta: dict[str, int]
    samples: np.ndarray

    @property
    def key(self):
        return self.meta["run"], self.meta["seq"]

    @property
    def filename(self):
        return "dual_{run:08X}_{seq:06d}_V3_{seg3}_V2_{seg2}.csv".format(**self.meta)

    def save(self, folder: Path) -> Path:
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / self.filename
        if path.exists():
            old = load_pair(path)
            if old.meta == self.meta and np.array_equal(old.samples, self.samples):
                return path
            raise ValueError("同名文件内容不同，请另选保存目录")
        values = [self.meta[k] for k in KEYS]
        check = crc_hqx(struct.pack(">17I", *values), 0xFFFF)
        with path.open("x", encoding="utf-8-sig", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(["RockSensor-Dual-v1", *KEYS, "meta_crc"])
            writer.writerow(["values", *values, check])
            writer.writerow(LABELS)
            writer.writerows([i, *row] for i, row in enumerate(self.samples.tolist()))
        return path


def load_pair(path: Path) -> DualSegment:
    with path.open(encoding="utf-8-sig", newline="") as f:
        r = csv.reader(f)
        if next(r, []) != ["RockSensor-Dual-v1", *KEYS, "meta_crc"]:
            raise ValueError("请选择双板八通道 CSV")
        values = next(r, [])
        if len(values) != 19 or values[0] != "values" or next(r, []) != LABELS:
            raise ValueError("配对信息缺失")
        numbers = list(map(int, values[1:-1]))
        if (any(not 0 <= n <= 0xFFFFFFFF for n in numbers)
                or crc_hqx(struct.pack(">17I", *numbers), 0xFFFF) != int(values[-1])):
            raise ValueError("配对信息 CRC 失败")
        meta = dict(zip(KEYS, numbers))
        rows = np.asarray(list(r), dtype=np.int64)
    if (rows.shape != (POINTS, 9) or not np.array_equal(rows[:, 0], np.arange(POINTS))
            or meta["points"] != POINTS or not meta["run"] or not meta["wave2"] or not meta["wave3"]
            or min(meta["seg2"], meta["seg3"]) < meta["seq"]
            or (meta["seg2"] ^ meta["seq"]) & 1 or (meta["seg3"] ^ meta["seq"]) & 1
            or meta["tv_valid"] not in (0, 1) or meta["temp_raw"] > 4095
            or rows[:, 1:].min() < -8388608 or rows[:, 1:].max() > 8388607):
        raise ValueError("点序、数量或 24 位采样值异常")
    data = rows[:, 1:].astype(np.int32)
    _check(meta, _pack(data))
    return DualSegment(meta, data)


class PairReceiver:
    def __init__(self):
        self.reset()

    def reset(self):
        self._meta = None
        self._raw = bytearray()
        self._next = 0

    def push(self, meta, raw) -> DualSegment | None:
        ident = {k: meta[k] for k in KEYS}
        if meta["packet"] == 0:
            partial = self._next
            self.reset()
            self._meta = ident
            if partial:
                self._raw.extend(raw)
                self._next = 1
                raise ValueError("上一段未收齐，已舍弃并开始新段")
        if meta["packet"] != self._next or self._meta != ident:
            had = self._meta is not None
            self.reset()
            if had:
                raise ValueError("双板段丢包或编号变化，已丢弃整段")
            return None
        self._raw.extend(raw)
        self._next += 1
        if self._next < 63:
            return None
        buf = bytes(self._raw)
        self.reset()
        _check(ident, buf)
        b = np.frombuffer(buf, np.uint8).reshape(POINTS, 8, 3).astype(np.int32)
        u = (b[:, :, 0] << 16) | (b[:, :, 1] << 8) | b[:, :, 2]
        return DualSegment(ident, (u ^ 0x800000) - 0x800000)

    @property
    def partial(self):
        return self._next > 0


@dataclass(frozen=True)
class Timing:
    delay_us: float | None
    head_us: float | None
    tail_us: float | None
    delta_us: float | None
    quality: float
    reason: str


def _wrap(p):
    return (p + math.pi) % (2 * math.pi) - math.pi


def _fit(v, f):
    # Separate gains and offsets, shared source frequency. Delayed V2 => positive.
    t = (np.arange(len(v), dtype=float) - (len(v)-1)/2) * (2*math.pi*f/RATE)
    design = np.column_stack((np.sin(t), np.cos(t), np.ones_like(t)))
    coef = np.linalg.lstsq(design, v, rcond=None)[0]
    residual = v - design @ coef
    var = np.sum((v-v.mean(axis=0))**2, axis=0)
    q = 1.0 - np.sum(residual**2, axis=0)/np.maximum(var, 1.0)
    phase = np.arctan2(coef[1], coef[0])
    return _wrap(float(phase[0]-phase[1])), float(min(q))


def timing(seg: DualSegment, ch3: int, ch2: int, freq: float) -> Timing:
    if not math.isfinite(freq) or not 0 < freq < RATE/2:
        raise ValueError("信号频率必须低于采样率的一半")
    v = seg.samples[:, [ch3, 4+ch2]].astype(float)
    reason = ""
    if len(v) * freq / RATE < 6:
        reason = "周期数不足"
    elif np.max(v) >= 8388607 or np.min(v) <= -8388608:
        reason = "疑似削顶"
    elif np.min(np.ptp(v, axis=0)) < 32:
        reason = "幅度太小"
    if reason:
        return Timing(None, None, None, None, 0.0, reason)
    ang, q = _fit(v, freq)
    a, qa = _fit(v[:500], freq)
    b, qb = _fit(v[500:], freq)
    quality = min(q, qa, qb)
    if quality < 0.90:
        return Timing(None, None, None, None, quality, "频率不符或失真")
    scale = 1e6/(2*math.pi*freq)
    return Timing(ang*scale, a*scale, b*scale, _wrap(b-a)*scale, quality, "")


def timing_stats(values, freq):
    if not values:
        return None
    k = 2*math.pi*freq / 1e6
    phi = np.asarray(values, float)*k
    center = np.mean(np.exp(1j * phi))
    if abs(center) < 1e-6:
        return None
    angle = np.angle(center)
    diffs = np.angle(np.exp(1j * (phi-angle)))/k
    return float(angle/k), float(np.std(diffs)), float(np.ptp(diffs))
