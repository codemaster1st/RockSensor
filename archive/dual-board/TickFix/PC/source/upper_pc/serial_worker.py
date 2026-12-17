from __future__ import annotations

import re
from threading import Lock
from time import monotonic

from PySide6.QtCore import QThread, Signal

from .protocol import SegmentTelemetry, StreamParser
from .download_control import DownloadControl
from .dual_data import PairReceiver


class SerialWorker(QThread):
    connected = Signal(str)
    disconnected = Signal()
    text_received = Signal(str)
    wave_received = Signal(dict, object)
    dual_received = Signal(object)
    error = Signal(str)
    bytes_received = Signal(int)
    bytes_sent = Signal(int)
    download_state_changed = Signal(str)

    def __init__(
        self,
        port: str,
        baudrate: int = 115200,
        parent=None,
    ) -> None:
        super().__init__(parent)
        self._port = port
        self._baudrate = baudrate
        self._running = False
        self._serial = None
        self._serial_lock = Lock()
        self._parser = StreamParser()
        self._download = DownloadControl(baudrate)
        self._pairs = PairReceiver()
        self._dual = False
        self._seen = 0
        self._summary_ok = False
        self._damaged = False
        self._pending_segment_tv: SegmentTelemetry | None = None
        self._published_download_state = "idle"

    def _publish_download_state(self) -> None:
        # Publish in mutation order: a GUI-thread request must not post an old
        # pending state after the communication thread has already confirmed it.
        with self._serial_lock:
            state = self._download.state
            if state != self._published_download_state:
                self._published_download_state = state
                self.download_state_changed.emit(state)

    def run(self) -> None:
        try:
            import serial
        except ImportError as exc:
            self.error.emit(f"pyserial is not installed: {exc}")
            return

        self._running = True
        try:
            ser = serial.Serial(
                port=self._port,
                baudrate=self._baudrate,
                bytesize=serial.EIGHTBITS,
                parity=serial.PARITY_NONE,
                stopbits=serial.STOPBITS_ONE,
                timeout=0.01,
                write_timeout=1.0,
            )
        except serial.SerialException as exc:
            self.error.emit(f"Open serial port failed: {exc}")
            self._running = False
            return

        with self._serial_lock:
            self._serial = ser

        self.connected.emit(f"{self._port} @ {self._baudrate}")
        try:
            while self._running:
                try:
                    # Wait for one byte, then drain only bytes already available.
                    # A short tail packet must not wait for a 512-byte batch.
                    data = ser.read(1)
                    received_at = monotonic()
                    if data:
                        available = min(ser.in_waiting, 4096)
                        if available:
                            data += ser.read(available)
                except serial.SerialException as exc:
                    self.error.emit(f"Serial read failed: {exc}")
                    break

                if data:
                    self.bytes_received.emit(len(data))
                    try:
                        self._process_received(data, received_at)
                    except (serial.SerialException, OSError) as exc:
                        self.error.emit(f"Serial receive status failed: {exc}")
                        break
                with self._serial_lock:
                    timeout_error = self._download.poll()
                self._publish_download_state()
                if timeout_error:
                    self.error.emit(timeout_error)
        finally:
            with self._serial_lock:
                self._serial = None
                self._pending_segment_tv = None
                self._download.finish("disconnected")
            try:
                ser.close()
            except Exception:
                pass
            self._running = False
            self._publish_download_state()
            self.disconnected.emit()

    def _process_received(self, data: bytes, received_at: float | None = None) -> None:
        """Run in the communication thread, before posting waveform work to Qt."""
        if received_at is None:
            received_at = monotonic()
        events = self._parser.feed(data)
        for index, event in enumerate(events):
            if event.kind == "text":
                bad = False
                with self._serial_lock:
                    self._pending_segment_tv = None
                    if self._dual and self._download.active:
                        summary = re.fullmatch(r"DUAL SENT=([0-9A-F]{8}) SKIPPED=([0-9A-F]{8})", event.text)
                        if summary:
                            self._summary_ok = (self._seen > 0 and int(summary[1], 16) == self._seen)
                        if event.text == "ACK PLAY DONE":
                            bad = not self._summary_ok or self._damaged or self._pairs.partial
                        elif event.text == "ACK PSTP" and self._download.stop_sent:
                            bad = self._damaged or self._pairs.partial
                    if bad:
                        self._download.finish("failed")
                    else:
                        self._download.observe_text(event.text)
                    if not self._download.active:
                        self._pairs.reset()
                        self._dual = False
                self._publish_download_state()
                self.text_received.emit(event.text)
                if bad:
                    self.error.emit(f"双板数据不完整，收到 {self._seen} 个有效段，请重新下载")
            elif event.kind in ("segment_tv", "segment_tv_error"):
                with self._serial_lock:
                    self._pending_segment_tv = event.segment_tv if self._download.active else None
                if event.kind == "segment_tv_error":
                    self.error.emit(event.text)
            elif event.kind == "dual":
                try:
                    with self._serial_lock:
                        if not self._dual or not self._download.active:
                            continue
                        pair = self._pairs.push(event.meta, event.payload)
                        if pair is None:
                            continue
                        self._seen += 1
                        ser = self._serial
                        if (self._download.state == "stop_pending" and
                                index == len(events)-1 and self._parser.buffered_bytes == 0 and
                                monotonic()-received_at < 0.010 and ser is not None and
                                ser.is_open and ser.in_waiting == 0 and
                                self._download.take_stop_at_boundary()):
                            self._write_locked(ser, b"PSTP")
                except ValueError as exc:
                    self._damaged = True
                    self.error.emit(str(exc))
                    continue
                self._publish_download_state()
                self.dual_received.emit(pair)
            elif event.kind == "wave":
                if self._dual:
                    self._damaged = True
                    self.error.emit("双板下载中收到了单板数据")
                    continue
                meta = event.meta or {}
                channels = event.channels or []
                with self._serial_lock:
                    reading = self._pending_segment_tv
                    self._pending_segment_tv = None
                    complete = self._download.observe_wave(meta, channels)
                    ser = self._serial
                    # Subsequent events, partial next input, queued serial bytes,
                    # or slow local processing mean this boundary is already old.
                    fresh = (complete and self._download.state == "stop_pending" and
                             index == len(events) - 1 and self._parser.buffered_bytes == 0 and
                             monotonic() - received_at < 0.010 and ser is not None and
                             ser.is_open and ser.in_waiting == 0)
                    if complete and fresh and self._download.take_stop_at_boundary():
                        self._write_locked(ser, b"PSTP")
                if (reading is not None and meta.get("packet_index") == 0
                        and reading.key == (meta.get("seg_idx"), meta.get("wave_id"))):
                    meta = dict(meta, segment_tv=reading)
                self._publish_download_state()
                self.wave_received.emit(meta, channels)
            elif event.kind == "error":
                with self._serial_lock:
                    self._damaged = True
                    self._pairs.reset()
                    self._pending_segment_tv = None
                    self._download.invalidate_segment()
                self.error.emit(event.text)
            elif event.kind == "unknown":
                with self._serial_lock:
                    self._damaged = True
                    self._pairs.reset()
                    self._pending_segment_tv = None
                    self._download.invalidate_segment()
                frame_type = (event.meta or {}).get("frame_type", -1)
                self.error.emit(f"Unknown frame type: 0x{frame_type:02X}")

    def _write_locked(self, ser, data: bytes) -> bool:
        try:
            written = ser.write(data)
            ser.flush()
            if written != len(data):
                raise OSError(f"partial serial write: {written}/{len(data)} bytes")
        except Exception as exc:
            if self._download.active:
                self._download.send_failed()
            self.error.emit(f"Serial write failed: {exc}")
            return False
        self.bytes_sent.emit(written)
        return True

    def stop(self) -> None:
        self._running = False
        with self._serial_lock:
            ser = self._serial
            self._pending_segment_tv = None
            self._download.finish("disconnected")
        self._publish_download_state()
        if ser is not None:
            try:
                ser.cancel_read()
            except Exception:
                pass

    def send_bytes(self, data: bytes) -> None:
        if not data:
            return

        with self._serial_lock:
            ser = self._serial
            if ser is None or not ser.is_open:
                self.error.emit("Serial port is not open")
                return
            if self._download.active:
                if data in (b"PSTP", b"STOP"):
                    self._download.request_stop()
                else:
                    self.error.emit("下载期间仅允许请求停止；指令未发送")
            elif data == b"PSTP":
                self.error.emit("当前没有活动下载，停止指令未发送")
            else:
                download = data in (b"PLAY", b"DPLY", b"DLST")
                if download:
                    self._dual = data != b"PLAY"
                    self._seen = 0
                    self._summary_ok = self._damaged = False
                    self._pairs.reset()
                    self._pending_segment_tv = None
                    self._download.start()
                if not self._write_locked(ser, data) and download:
                    self._download.finish("failed")
        self._publish_download_state()

    def send_command(self, command: str) -> None:
        self.send_bytes(command.encode("ascii"))

