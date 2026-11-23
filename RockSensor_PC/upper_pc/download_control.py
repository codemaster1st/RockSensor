"""One deferred legacy PSTP request, dispatched only at a validated segment end."""
from __future__ import annotations

from binascii import crc_hqx
from time import monotonic


class DownloadControl:
    def __init__(self, baudrate: int = 115200, clock=monotonic) -> None:
        self.clock = clock
        self.pending_timeout_s = max(5.0, 14898 * 10 / max(baudrate, 1) + 2.0)
        self.ack_timeout_s = 0.75
        self.state = "idle"
        self.active = False
        self.request_time = 0.0
        self.sent_time = 0.0
        self.stop_sent = False
        self._reset_segment()

    def _reset_segment(self) -> None:
        self._signature = None
        self._packet = 0
        self._sample = 0
        self._crc = 0xFFFF
        self._valid = False

    def start(self) -> None:
        self.active = True
        self.state = "downloading"
        self.request_time = self.sent_time = 0.0
        self.stop_sent = False
        self._reset_segment()

    def finish(self, state: str) -> None:
        self.active = False
        self.state = state
        self.request_time = self.sent_time = 0.0
        self.stop_sent = False
        self._reset_segment()

    def request_stop(self) -> bool:
        if not self.active or self.state in ("stop_pending", "waiting_ack"):
            return False
        self.request_time = self.clock()
        self.state = "stop_pending"
        return True

    def invalidate_segment(self) -> None:
        self._valid = False

    def observe_wave(self, meta: dict, channels: list[list[int]]) -> bool:
        """Validate ordering and CRC incrementally; no full-segment scan at the tail."""
        if not self.active:
            return False
        try:
            packet = int(meta["packet_index"])
            count = int(meta["packet_count"])
            points = int(meta["total_points"])
            words = int(meta["total_words"])
            start = int(meta["sample_index"])
            samples = int(meta["sample_count"])
            expected_crc = int(meta["data_crc"])
            signature = (int(meta["seg_idx"]), int(meta["wave_id"]), count,
                         points, words, expected_crc)
            if packet == 0:
                if (self._signature is not None and signature[:2] == self._signature[:2]
                        and self._packet > 0):
                    self.invalidate_segment()
                    return False
                self._reset_segment()
                self._signature = signature
                self._valid = (points > 0 and count == (points + 15) // 16 and
                               words == points * 6 and 0 <= expected_crc <= 0xFFFF)
            if (not self._valid or signature != self._signature or
                    packet != self._packet or start != self._sample or
                    samples != min(16, points - start) or samples <= 0 or
                    int(meta["channel_count"]) != 4 or int(meta["sample_bytes"]) != 3 or
                    len(channels) != 4 or any(len(c) != samples for c in channels)):
                self.invalidate_segment()
                return False
            payload = bytearray()
            for sample in zip(*channels):
                for value in sample:
                    if not isinstance(value, int) or not -8388608 <= value <= 8388607:
                        self.invalidate_segment()
                        return False
                    payload.extend((value & 0xFFFFFF).to_bytes(3, "big"))
            self._crc = crc_hqx(payload, self._crc)
            self._packet += 1
            self._sample += samples
            return (self._packet == count and self._sample == points and
                    self._crc == expected_crc)
        except (KeyError, TypeError, ValueError, OverflowError):
            self.invalidate_segment()
            return False

    def take_stop_at_boundary(self) -> bool:
        if self.state != "stop_pending":
            return False
        self.state = "waiting_ack"
        self.sent_time = self.clock()
        self.stop_sent = True
        return True

    def send_failed(self) -> None:
        self.state = "stop_unconfirmed"

    def observe_text(self, text: str) -> None:
        if not self.active:
            return
        if text == "ACK PSTP" and self.stop_sent:
            self.finish("stopped")
        elif text == "ACK PLAY DONE":
            self.finish("completed")
        elif text.startswith("ERR "):
            self.finish("failed")

    def poll(self) -> str | None:
        now = self.clock()
        if self.state == "waiting_ack" and now - self.sent_time >= self.ack_timeout_s:
            self.state = "stop_unconfirmed"
            return ("停止确认超时，尚未确认设备停止；继续接收。若波形继续，可再次请求停止；"
                    "若已无波形而仅温压更新，请关闭并重新打开串口后查询状态")
        if self.state == "stop_pending" and now - self.request_time >= self.pending_timeout_s:
            self.state = "stop_unconfirmed"
            return "等待完整段结束超时，停止指令尚未发送；继续接收，可再次请求停止"
        return None
