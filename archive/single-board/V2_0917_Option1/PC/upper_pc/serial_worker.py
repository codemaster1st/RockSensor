from __future__ import annotations

from threading import Lock

from PySide6.QtCore import QThread, Signal

from .protocol import StreamParser


class SerialWorker(QThread):
    connected = Signal(str)
    disconnected = Signal()
    text_received = Signal(str)
    wave_received = Signal(dict, object)
    error = Signal(str)
    bytes_received = Signal(int)
    bytes_sent = Signal(int)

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
                timeout=0.05,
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
                    data = ser.read(512)
                except serial.SerialException as exc:
                    self.error.emit(f"Serial read failed: {exc}")
                    break

                if not data:
                    continue

                self.bytes_received.emit(len(data))
                for event in self._parser.feed(data):
                    if event.kind == "text":
                        self.text_received.emit(event.text)
                    elif event.kind == "wave":
                        self.wave_received.emit(event.meta or {}, event.channels or [])
                    elif event.kind == "error":
                        self.error.emit(event.text)
                    elif event.kind == "unknown":
                        frame_type = (event.meta or {}).get("frame_type", -1)
                        self.error.emit(f"Unknown frame type: 0x{frame_type:02X}")
        finally:
            with self._serial_lock:
                self._serial = None
            try:
                ser.close()
            except Exception:
                pass
            self._running = False
            self.disconnected.emit()

    def stop(self) -> None:
        self._running = False
        with self._serial_lock:
            ser = self._serial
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
            try:
                written = ser.write(data)
                ser.flush()
            except Exception as exc:
                self.error.emit(f"Serial write failed: {exc}")
                return

        self.bytes_sent.emit(written)

    def send_command(self, command: str) -> None:
        self.send_bytes(command.encode("ascii"))

