from __future__ import annotations

import re
import sys
from pathlib import Path

from PySide6.QtCore import QTimer
from PySide6.QtWidgets import QLabel, QMainWindow, QStatusBar, QTabWidget

from .capture_page import CapturePage
from .data_store import SegmentStore
from .download_page import DownloadPage
from .dual_page import DualPage
from .playback_page import PlaybackPage
from .protocol import build_capture_command, parse_stat_line, parse_temperature_voltage_line
from .serial_worker import SerialWorker
from .telemetry import TelemetryState
from .temperature import load_thermistor_config


def _temperature_config_path() -> Path:
    """Use the project config for its packaged launcher; remain portable alone."""
    if getattr(sys, "frozen", False):
        executable_dir = Path(sys.executable).resolve().parent
        project_dir = executable_dir.parent.parent
        if (project_dir / "run_app.bat").is_file() and (project_dir / "upper_pc").is_dir():
            return project_dir / "temperature_config.json"
        return executable_dir / "temperature_config.json"
    return Path(__file__).resolve().parent.parent / "temperature_config.json"


class MainWindow(QMainWindow):
    def __init__(self, *, temperature_config_path: Path | None = None) -> None:
        super().__init__()
        self.setWindowTitle("岩石声纹传感器  ·  V3 + V2 双板同步采集  ·  20261214")
        self.resize(1280, 820)
        self.setMinimumSize(980, 680)

        self.worker: SerialWorker | None = None
        self._capture_active = False
        self._download_active = False
        self.temperature_config_path = (
            Path(temperature_config_path)
            if temperature_config_path is not None
            else _temperature_config_path()
        )
        temperature_config, temperature_config_error = load_thermistor_config(
            self.temperature_config_path
        )
        self.telemetry = TelemetryState(
            temperature_config=temperature_config,
            temperature_config_error=temperature_config_error,
        )
        self.segment_store = SegmentStore()
        self.capture_page = CapturePage()
        self.capture_page.capture_button.setText("开始双板采集")
        self.capture_page.clear_button.hide()
        self.dual_page = DualPage(temperature_config)
        self.download_page = DownloadPage(self.segment_store, temperature_config=temperature_config)
        self.playback_page = PlaybackPage(temperature_config=temperature_config)

        tabs = QTabWidget()
        tabs.addTab(self.capture_page, "\u4e32\u53e3\u901a\u4fe1")
        tabs.addTab(self.dual_page, "双板同步与回放")
        tabs.addTab(self.download_page, "V3 单板下载")
        tabs.addTab(self.playback_page, "单板回放")
        self.setCentralWidget(tabs)
        self.setStatusBar(QStatusBar())
        self.telemetry_label = QLabel()
        self.telemetry_label.setToolTip("V3 的实时电压和温度，历史值见对应数据段")
        self.telemetry_label.setWordWrap(True)
        self.telemetry_label.setMinimumWidth(460)
        # Reserve two lines so the first long diagnostic cannot be clipped.
        self.telemetry_label.setMinimumHeight(2 * self.telemetry_label.fontMetrics().lineSpacing())
        self.statusBar().addPermanentWidget(self.telemetry_label)
        self._telemetry_timer = QTimer(self)
        self._telemetry_timer.setInterval(500)
        self._telemetry_timer.timeout.connect(self._refresh_telemetry)
        self._telemetry_timer.start()
        self._refresh_telemetry()

        self._connect_signals()
        self._apply_style()

    def _connect_signals(self) -> None:
        self.capture_page.open_requested.connect(self.open_serial)
        self.capture_page.close_requested.connect(self.close_serial)
        self.capture_page.command_requested.connect(self.send_command)
        self.capture_page.capture_requested.connect(self.start_capture)
        self.dual_page.command.connect(self.send_command)
        self.dual_page.capture.connect(self.capture_page._start_capture)
        self.dual_page.problem.connect(self._on_error)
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
        self.worker.dual_received.connect(self.dual_page.add_segment)
        self.worker.error.connect(self._on_error)
        self.worker.bytes_received.connect(self.capture_page.note_rx)
        self.worker.bytes_sent.connect(self.capture_page.note_tx)
        self.worker.download_state_changed.connect(self._on_download_state)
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
        self.send_bytes(command.encode("ascii"))

    def send_bytes(self, data: bytes) -> None:
        if self.worker is None:
            self._on_error("Serial port is not open")
            return
        # Guard the final send path as well as the button: ASCII and HEX manual input
        # must not bypass the acquisition restriction. No new request/ACK protocol.
        if self._capture_active and data != b"STOP":
            self._on_error("采集期间仅允许 STOP；STAT 和其他命令未发送")
            return
        if self._download_active:
            if data not in (b"PSTP", b"STOP"):
                self._on_error("下载期间仅允许请求停止；STAT、NAND和其他命令未发送")
                return
            self.worker.send_bytes(b"PSTP")
            return
        if data == b"PSTP":
            self._on_error("当前没有活动下载，停止指令未发送")
            return
        if data in (b"DLST", b"DPLY"):
            self.dual_page.begin()
        if data in (b"PLAY", b"DLST", b"DPLY"):
            self._on_download_state("downloading")
        if data == b"CAPS" or re.fullmatch(rb"CAPT[0-9A-Fa-f]{8}", data):
            self._set_capture_active(True)
            wait_ms = int(data[4:], 16) if data.startswith(b"CAPT") else 1000
            self.telemetry.stale_after_s = max(3.0, wait_ms / 1000 + 3.0)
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
        self._set_capture_active(False)
        self._on_download_state("idle")
        self.telemetry.set_connected(True)
        self._refresh_telemetry()
        self.capture_page.set_connected(True, label)
        self.download_page.set_connected(True)
        self._apply_transfer_controls()
        self.capture_page.append_text(f"[CONNECTED] {label}")
        self.download_page.append_text(f"[CONNECTED] {label}")
        self.statusBar().showMessage(f"\u5df2\u8fde\u63a5 {label}")

    def _on_disconnected(self) -> None:
        self._on_download_state("disconnected")
        self._set_capture_active(False)
        self.telemetry.set_connected(False)
        self._refresh_telemetry()
        self.capture_page.set_connected(False)
        self.download_page.set_connected(False)
        self._apply_transfer_controls()
        self.statusBar().showMessage("\u4e32\u53e3\u5df2\u65ad\u5f00")

    def _on_worker_finished(self) -> None:
        self.worker = None

    def _on_text_received(self, text: str) -> None:
        reading = parse_temperature_voltage_line(text)
        if reading is not None:
            self.telemetry.update(reading)
            self._refresh_telemetry()
            return
        self.capture_page.append_text(text)
        self.download_page.append_text(text)
        self.dual_page.status(text)
        if text.startswith("TV "):
            self.capture_page.append_error("温压报文格式无效，未更新显示")
        if text.startswith(("ACK CAPT ", "ACK CAPS")):
            self._set_capture_active(True)
            if text == "ACK CAPS":
                self.telemetry.stale_after_s = 4.0
        elif text == "ACK STOP DONE" or text.startswith("ERR "):
            self._set_capture_active(False)
        stat = parse_stat_line(text)
        if stat:
            state = stat.get("S", "-")
            if state != "-":
                self._set_capture_active(state == "CAPTURING")
            waves = stat.get("WAVES", "-")
            points = _parse_stat_number(stat.get("POINTS"))
            wait_ms = _parse_stat_number(stat.get("WAIT_MS"))
            points_text = "-" if points is None else str(points)
            wait_text = "-" if wait_ms is None else str(wait_ms)
            self.statusBar().showMessage(
                f"\u72b6\u6001 {state}, WAVES={waves}, POINTS={points_text}, "
                f"WAIT={wait_text} ms"
            )

    def _set_capture_active(self, active: bool) -> None:
        self._capture_active = active
        if not active:
            self.telemetry.stale_after_s = 3.0
        self.capture_page.set_capture_active(active)
        self.download_page.start_button.setEnabled(
            self.capture_page._is_connected and not active and not self._download_active
        )
        self._apply_transfer_controls()

    def _on_download_state(self, state: str) -> None:
        active = state in ("downloading", "stop_pending", "waiting_ack", "stop_unconfirmed")
        self._download_active = active
        self.download_page.set_download_state(state)
        self._apply_transfer_controls()
        messages = {
            "stop_pending": "已记录停止请求，等待当前段下载完成",
            "waiting_ack": "停止指令已在段间发出，等待设备确认",
            "stop_unconfirmed": "停止未确认，仍在接收数据",
            "stopped": "设备已确认停止下载",
            "completed": "下载完成",
            "failed": "下载异常结束",
        }
        if state in messages:
            self.statusBar().showMessage(messages[state])

    def _apply_transfer_controls(self) -> None:
        page = self.capture_page
        connected = page._is_connected
        busy = self._capture_active or self._download_active
        self.dual_page.set_controls(connected, self._capture_active, self._download_active)
        for button in (page.capture_button, page.stat_button, page.nand_health_button, page.clear_button):
            button.setEnabled(connected and not busy)
        page.capture_wait_input.setEnabled(not busy)
        page.stop_button.setEnabled(connected and not self._download_active)
        if self._download_active:
            page.manual_send_button.setToolTip("下载期间 STOP/PSTP 将在完整段后发送；其他命令禁用")
        else:
            page.manual_send_button.setToolTip("采集期间仅允许发送 STOP" if self._capture_active else "发送输入内容")
        self.download_page.start_button.setEnabled(connected and not busy)

    def _refresh_telemetry(self) -> None:
        voltage, temperature, status = self.telemetry.display()
        self.telemetry_label.setText(f"电池：{voltage}  |  温度：{temperature}  |  {status}")

    def _on_wave_received(self, meta: dict, channels: list[list[int]]) -> None:
        self.download_page.add_wave(meta, channels)

    def _on_error(self, text: str) -> None:
        self.dual_page.status("异常  " + text)
        self.capture_page.append_error(text)
        self.download_page.append_error(text)
        self.statusBar().showMessage(text)

    def _apply_style(self) -> None:
        self.setStyleSheet(
            """
            QMainWindow {
                background: #F3F5F8;
            }
            QStatusBar {
                background: #F3F5F8;
                color: #253041;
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
            QRadioButton {
                color: #253041;
                spacing: 6px;
            }
            QRadioButton:disabled {
                color: #64748B;
            }
            QRadioButton::indicator {
                width: 14px;
                height: 14px;
                border: 1px solid #8693A6;
                border-radius: 8px;
                background: #FFFFFF;
            }
            QRadioButton::indicator:checked {
                border-color: #2F6FAD;
                background: #2F6FAD;
            }
            QRadioButton::indicator:disabled {
                border-color: #CBD5E1;
                background: #E2E8F0;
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

