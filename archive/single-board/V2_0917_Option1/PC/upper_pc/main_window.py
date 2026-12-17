from __future__ import annotations

from PySide6.QtWidgets import QMainWindow, QStatusBar, QTabWidget

from .capture_page import CapturePage
from .data_store import SegmentStore
from .download_page import DownloadPage
from .playback_page import PlaybackPage
from .protocol import build_capture_command, parse_stat_line
from .serial_worker import SerialWorker


class MainWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("F28335 \u5ca9\u77f3\u4f20\u611f\u5668\u4e0a\u4f4d\u673a")
        self.resize(1280, 820)
        self.setMinimumSize(980, 680)

        self.worker: SerialWorker | None = None
        self.segment_store = SegmentStore()
        self.capture_page = CapturePage()
        self.download_page = DownloadPage(self.segment_store)
        self.playback_page = PlaybackPage()

        tabs = QTabWidget()
        tabs.addTab(self.capture_page, "\u4e32\u53e3\u901a\u4fe1")
        tabs.addTab(self.download_page, "\u6570\u636e\u4e0b\u8f7d")
        tabs.addTab(self.playback_page, "\u56de\u653e\u6570\u636e")
        self.setCentralWidget(tabs)
        self.setStatusBar(QStatusBar())

        self._connect_signals()
        self._apply_style()

    def _connect_signals(self) -> None:
        self.capture_page.open_requested.connect(self.open_serial)
        self.capture_page.close_requested.connect(self.close_serial)
        self.capture_page.command_requested.connect(self.send_command)
        self.capture_page.capture_requested.connect(self.start_capture)
        self.capture_page.manual_bytes_requested.connect(self.send_bytes)
        self.download_page.start_download_requested.connect(lambda: self.send_command("PLAY"))
        self.download_page.stop_download_requested.connect(lambda: self.send_command("PSTP"))

    def open_serial(self, port: str, baudrate: int) -> None:
        if self.worker is not None:
            self.close_serial()

        self.worker = SerialWorker(port, baudrate, self)
        self.worker.connected.connect(self._on_connected)
        self.worker.disconnected.connect(self._on_disconnected)
        self.worker.text_received.connect(self._on_text_received)
        self.worker.wave_received.connect(self._on_wave_received)
        self.worker.error.connect(self._on_error)
        self.worker.bytes_received.connect(self.capture_page.note_rx)
        self.worker.bytes_sent.connect(self.capture_page.note_tx)
        self.worker.finished.connect(self._on_worker_finished)
        self.worker.start()
        self.statusBar().showMessage(f"\u6b63\u5728\u6253\u5f00 {port} ...")

    def close_serial(self) -> None:
        if self.worker is None:
            return
        self.worker.stop()
        self.worker.wait(1500)
        if self.worker is not None and self.worker.isRunning():
            self.worker.terminate()
            self.worker.wait(500)
        self._on_disconnected()

    def send_command(self, command: str) -> None:
        if self.worker is None:
            self._on_error("Serial port is not open")
            return
        self.worker.send_command(command)

    def send_bytes(self, data: bytes) -> None:
        if self.worker is None:
            self._on_error("Serial port is not open")
            return
        self.worker.send_bytes(data)

    def start_capture(self, wait_ms: int) -> None:
        try:
            command = build_capture_command(wait_ms)
        except (TypeError, ValueError) as exc:
            self._on_error(str(exc))
            return
        self.send_bytes(command)

    def closeEvent(self, event) -> None:  # noqa: N802 - Qt API
        self.close_serial()
        event.accept()

    def _on_connected(self, label: str) -> None:
        self.capture_page.set_connected(True, label)
        self.download_page.set_connected(True)
        self.capture_page.append_text(f"[CONNECTED] {label}")
        self.download_page.append_text(f"[CONNECTED] {label}")
        self.statusBar().showMessage(f"\u5df2\u8fde\u63a5 {label}")

    def _on_disconnected(self) -> None:
        self.capture_page.set_connected(False)
        self.download_page.set_connected(False)
        self.statusBar().showMessage("\u4e32\u53e3\u5df2\u65ad\u5f00")

    def _on_worker_finished(self) -> None:
        self.worker = None

    def _on_text_received(self, text: str) -> None:
        self.capture_page.append_text(text)
        self.download_page.append_text(text)
        stat = parse_stat_line(text)
        if stat:
            state = stat.get("S", "-")
            waves = stat.get("WAVES", "-")
            points = _parse_stat_number(stat.get("POINTS"))
            wait_ms = _parse_stat_number(stat.get("WAIT_MS"))
            points_text = "-" if points is None else str(points)
            wait_text = "-" if wait_ms is None else str(wait_ms)
            self.statusBar().showMessage(
                f"\u72b6\u6001 {state}, WAVES={waves}, POINTS={points_text}, "
                f"WAIT={wait_text} ms"
            )

    def _on_wave_received(self, meta: dict, channels: list[list[int]]) -> None:
        self.download_page.add_wave(meta, channels)

    def _on_error(self, text: str) -> None:
        self.capture_page.append_error(text)
        self.download_page.append_error(text)
        self.statusBar().showMessage(text)

    def _apply_style(self) -> None:
        self.setStyleSheet(
            """
            QMainWindow {
                background: #F3F5F8;
            }
            QTabWidget::pane {
                border: 1px solid #C9D1DC;
                background: #F3F5F8;
            }
            QTabBar::tab {
                min-width: 96px;
                min-height: 30px;
                padding: 5px 14px;
                color: #2B3440;
                background: #E8EDF3;
                border: 1px solid #C9D1DC;
                border-bottom: none;
            }
            QTabBar::tab:selected {
                background: #FFFFFF;
                color: #111827;
                font-weight: 600;
            }
            QGroupBox {
                border: 1px solid #C9D1DC;
                border-radius: 6px;
                margin-top: 10px;
                padding: 10px;
                background: #FFFFFF;
            }
            QGroupBox::title {
                subcontrol-origin: margin;
                left: 10px;
                padding: 0 4px;
                color: #1F2937;
                font-weight: 600;
            }
            QLabel {
                color: #253041;
            }
            QPushButton {
                min-height: 30px;
                padding: 4px 14px;
                border: 1px solid #B8C2CF;
                border-radius: 4px;
                background: #F8FAFC;
                color: #111827;
            }
            QPushButton:hover {
                background: #EEF4FB;
            }
            QPushButton:pressed {
                background: #DDEAF7;
            }
            QPushButton:disabled {
                color: #94A3B8;
                background: #F1F5F9;
            }
            QPushButton#DangerButton {
                color: #8F1D1D;
                border-color: #D6A5A5;
                background: #FFF7F7;
            }
            QLineEdit, QComboBox {
                min-height: 30px;
                border: 1px solid #B8C2CF;
                border-radius: 4px;
                padding: 3px 30px 3px 8px;
                background: #FFFFFF;
                color: #111827;
                selection-background-color: #2F6FAD;
                selection-color: #FFFFFF;
            }
            QComboBox:disabled {
                background: #F1F5F9;
                color: #64748B;
            }
            QComboBox::drop-down {
                subcontrol-origin: padding;
                subcontrol-position: top right;
                width: 26px;
                border-left: 1px solid #C9D1DC;
                border-top-right-radius: 4px;
                border-bottom-right-radius: 4px;
                background: #F8FAFC;
            }
            QComboBox::down-arrow {
                width: 0;
                height: 0;
                border-left: 5px solid transparent;
                border-right: 5px solid transparent;
                border-top: 6px solid #475569;
                margin-right: 8px;
            }
            QComboBox QAbstractItemView {
                background: #FFFFFF;
                color: #111827;
                border: 1px solid #6B7A90;
                selection-background-color: #2F6FAD;
                selection-color: #FFFFFF;
                outline: 0;
            }
            QComboBox QAbstractItemView::item {
                min-height: 28px;
                padding: 5px 8px;
                color: #111827;
            }
            QComboBox QAbstractItemView::item:hover {
                background: #EEF4FB;
                color: #111827;
            }
            QComboBox QAbstractItemView::item:selected {
                background: #2F6FAD;
                color: #FFFFFF;
            }
            QPlainTextEdit {
                font-family: Consolas, "Microsoft YaHei UI";
                font-size: 10pt;
                background: #101820;
                color: #D9E6F2;
                border: 1px solid #253446;
                border-radius: 4px;
            }
            QTableWidget {
                background: #FFFFFF;
                color: #111827;
                gridline-color: #D6DEE8;
                selection-background-color: #DDEAF7;
                selection-color: #111827;
                border: 1px solid #C9D1DC;
                border-radius: 4px;
            }
            QHeaderView::section {
                background: #EEF2F7;
                color: #253041;
                font-weight: 600;
                padding: 5px 8px;
                border: none;
                border-right: 1px solid #D6DEE8;
                border-bottom: 1px solid #D6DEE8;
            }
            QLabel#StateLabel {
                padding: 4px 8px;
                border-radius: 4px;
                color: #7A1D1D;
                background: #FFF1F1;
                font-weight: 600;
            }
            QLabel#StateLabel[connected="true"] {
                color: #0F6B43;
                background: #EAF8F0;
            }
            QLabel#CounterLabel, QLabel#MetaValue {
                color: #111827;
                font-family: Consolas, "Microsoft YaHei UI";
                font-weight: 600;
            }
            QLabel#MetaName {
                color: #64748B;
                font-weight: 600;
            }
            """
        )


def _parse_stat_number(value: str | None) -> int | None:
    if value is None:
        return None
    try:
        return int(value, 0)
    except ValueError:
        return None
