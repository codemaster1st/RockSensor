from __future__ import annotations

from PySide6.QtCore import QRegularExpression, Signal
from PySide6.QtGui import QRegularExpressionValidator
from PySide6.QtWidgets import (
    QComboBox,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListView,
    QMessageBox,
    QPlainTextEdit,
    QPushButton,
    QRadioButton,
    QSizePolicy,
    QVBoxLayout,
    QWidget,
)

from .protocol import CAPTURE_WAIT_MAX_MS, CAPTURE_WAIT_MIN_MS, parse_hex_bytes


class CapturePage(QWidget):
    open_requested = Signal(str, int)
    close_requested = Signal()
    command_requested = Signal(str)
    capture_requested = Signal(int)
    manual_bytes_requested = Signal(bytes)

    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self._is_connected = False
        self._capture_active = False
        self._rx_total = 0
        self._tx_total = 0

        self.port_combo = QComboBox()
        self.port_combo.setMinimumWidth(240)
        self.port_combo.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)

        self.baud_combo = QComboBox()
        self.baud_combo.addItems(["115200", "57600", "38400", "19200", "9600"])
        self.baud_combo.setMinimumWidth(112)
        self._configure_combo_popup(self.port_combo, min_popup_width=360)
        self._configure_combo_popup(self.baud_combo, min_popup_width=132)
        self.refresh_button = QPushButton("\u5237\u65b0\u7aef\u53e3")
        self.open_button = QPushButton("\u6253\u5f00\u4e32\u53e3")

        self.connection_label = QLabel("\u672a\u8fde\u63a5")
        self.connection_label.setObjectName("StateLabel")
        self.counter_label = QLabel("RX 0 B / TX 0 B")
        self.counter_label.setObjectName("CounterLabel")

        self.capture_button = QPushButton("\u5f00\u59cb\u91c7\u96c6")
        self.stop_button = QPushButton("\u7ed3\u675f\u91c7\u96c6")
        self.stat_button = QPushButton("\u67e5\u8be2\u72b6\u6001")
        self.nand_health_button = QPushButton("NAND 健康查询")
        self.clear_button = QPushButton("\u6e05\u7a7a NAND")
        self.clear_button.setObjectName("DangerButton")

        self.capture_points_value = QLabel("1000\uff08\u56fa\u5b9a\uff09")
        self.capture_points_value.setObjectName("MetaValue")
        self.capture_wait_input = QLineEdit("100")
        self.capture_wait_input.setMaxLength(10)
        self.capture_wait_input.setMaximumWidth(180)
        self.capture_wait_input.setValidator(
            QRegularExpressionValidator(QRegularExpression(r"[0-9]{1,10}"), self)
        )

        self.ascii_radio = QRadioButton("文本命令（ASCII）")
        self.hex_radio = QRadioButton("十六进制字节（HEX）")
        self.ascii_radio.setChecked(True)
        self.ascii_radio.setToolTip("\u6309 ASCII \u6587\u672c\u53d1\u9001\uff0c\u4f8b\u5982 CAPS\u3001STOP\u3001STAT\u3002")
        self.hex_radio.setToolTip("\u6309\u539f\u59cb\u5b57\u8282\u53d1\u9001\uff0c\u4f8b\u5982 43 41 50 53 \u7b49\u4ef7\u4e8e CAPS\u3002")
        self.manual_input = QLineEdit()
        self.manual_input.setPlaceholderText('例如：STAT 或 NAND（无需换行）')
        self.manual_input.setToolTip("\u624b\u52a8\u53d1\u9001\u7ed9\u4e0b\u4f4d\u673a\u7684\u5185\u5bb9\u3002\u6587\u672c\u6a21\u5f0f\u4e0d\u4f1a\u81ea\u52a8\u8ffd\u52a0\u6362\u884c\u3002")
        self.manual_send_button = QPushButton("\u53d1\u9001\u8f93\u5165")
        self.manual_send_button.setToolTip("\u5c06\u8f93\u5165\u6846\u5185\u5bb9\u6309\u9009\u5b9a\u683c\u5f0f\u53d1\u9001\u5230\u4e32\u53e3\u3002")
        self.clear_log_button = QPushButton("\u6e05\u7a7a\u65e5\u5fd7")
        self.clear_log_button.setToolTip("\u53ea\u6e05\u7a7a\u754c\u9762\u4e0a\u7684\u6587\u672c\u65e5\u5fd7\uff0c\u4e0d\u4f1a\u6e05\u7a7a NAND\u3002")

        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(3000)

        self._build_ui()
        self._connect_signals()
        self.refresh_ports()
        self.set_connected(False)

    def _configure_combo_popup(self, combo: QComboBox, min_popup_width: int) -> None:
        view = QListView(combo)
        view.setUniformItemSizes(True)
        view.setMinimumWidth(min_popup_width)
        view.setObjectName("ComboPopup")
        view.setStyleSheet(
            """
            QListView#ComboPopup {
                background: #FFFFFF;
                color: #111827;
                border: 1px solid #6B7A90;
                padding: 4px;
                outline: 0;
                show-decoration-selected: 1;
                selection-background-color: #2F6FAD;
                selection-color: #FFFFFF;
            }
            QListView#ComboPopup::item {
                min-height: 28px;
                padding: 5px 8px;
                color: #111827;
            }
            QListView#ComboPopup::item:hover {
                background: #EEF4FB;
                color: #111827;
            }
            QListView#ComboPopup::item:selected {
                background: #2F6FAD;
                color: #FFFFFF;
            }
            """
        )
        combo.setView(view)
        combo.setMaxVisibleItems(12)
        combo.setMinimumHeight(34)
        combo.setStyleSheet(
            """
            QComboBox {
                color: #111827;
                background: #FFFFFF;
                selection-background-color: #2F6FAD;
                selection-color: #FFFFFF;
            }
            """
        )

    def _build_ui(self) -> None:
        root = QVBoxLayout(self)
        root.setContentsMargins(14, 14, 14, 14)
        root.setSpacing(10)

        serial_box = QGroupBox("\u4e32\u53e3\u8fde\u63a5")
        serial_layout = QGridLayout(serial_box)
        serial_layout.setHorizontalSpacing(10)
        serial_layout.setVerticalSpacing(8)
        serial_layout.addWidget(QLabel("\u7aef\u53e3"), 0, 0)
        serial_layout.addWidget(self.port_combo, 0, 1)
        serial_layout.addWidget(self.refresh_button, 0, 2)
        serial_layout.addWidget(QLabel("\u6ce2\u7279\u7387"), 0, 3)
        serial_layout.addWidget(self.baud_combo, 0, 4)
        serial_layout.addWidget(self.open_button, 0, 5)
        serial_layout.addWidget(QLabel("\u72b6\u6001"), 1, 0)
        serial_layout.addWidget(self.connection_label, 1, 1, 1, 2)
        serial_layout.addWidget(self.counter_label, 1, 3, 1, 3)
        serial_layout.setColumnStretch(1, 1)
        root.addWidget(serial_box)

        capture_settings_box = QGroupBox("\u91c7\u96c6\u53c2\u6570")
        capture_settings_layout = QGridLayout(capture_settings_box)
        capture_settings_layout.setHorizontalSpacing(10)
        capture_settings_layout.addWidget(QLabel("\u91c7\u96c6\u70b9\u6570"), 0, 0)
        capture_settings_layout.addWidget(self.capture_points_value, 0, 1)
        capture_settings_layout.addWidget(QLabel("\u989d\u5916\u7b49\u5f85\u65f6\u95f4"), 0, 2)
        capture_settings_layout.addWidget(self.capture_wait_input, 0, 3)
        capture_settings_layout.addWidget(QLabel("ms"), 0, 4)
        capture_settings_layout.setColumnStretch(5, 1)
        root.addWidget(capture_settings_box)

        command_box = QGroupBox("\u5e38\u7528\u547d\u4ee4")
        command_layout = QHBoxLayout(command_box)
        command_layout.setSpacing(8)
        command_layout.addWidget(self.capture_button)
        command_layout.addWidget(self.stop_button)
        command_layout.addWidget(self.stat_button)
        command_layout.addWidget(self.nand_health_button)
        command_layout.addWidget(self.clear_button)
        command_layout.addStretch(1)
        root.addWidget(command_box)

        manual_box = QGroupBox("\u624b\u52a8\u53d1\u9001")
        manual_layout = QGridLayout(manual_box)
        manual_layout.setHorizontalSpacing(10)
        manual_layout.addWidget(QLabel("发送格式"), 0, 0)
        mode_layout = QHBoxLayout()
        mode_layout.setSpacing(18)
        mode_layout.addWidget(self.ascii_radio)
        mode_layout.addWidget(self.hex_radio)
        mode_layout.addStretch(1)
        manual_layout.addLayout(mode_layout, 0, 1, 1, 3)
        manual_layout.addWidget(QLabel("\u53d1\u9001\u5185\u5bb9"), 1, 0)
        manual_layout.addWidget(self.manual_input, 1, 1)
        manual_layout.addWidget(self.manual_send_button, 1, 2)
        manual_layout.addWidget(self.clear_log_button, 1, 3)
        manual_layout.setColumnStretch(1, 1)
        root.addWidget(manual_box)

        log_box = QGroupBox("\u4e0b\u4f4d\u673a\u6587\u672c\u72b6\u6001")
        log_layout = QVBoxLayout(log_box)
        log_layout.addWidget(self.log)
        root.addWidget(log_box, 1)

    def _connect_signals(self) -> None:
        self.refresh_button.clicked.connect(self.refresh_ports)
        self.open_button.clicked.connect(self._on_open_clicked)
        self.capture_button.clicked.connect(self._start_capture)
        self.stop_button.clicked.connect(lambda: self._send_command("STOP"))
        self.stat_button.clicked.connect(lambda: self._send_command("STAT"))
        self.nand_health_button.clicked.connect(lambda: self._send_command("NAND"))
        self.clear_button.clicked.connect(self._confirm_clear)
        self.manual_send_button.clicked.connect(self._send_manual)
        self.manual_input.returnPressed.connect(self._send_manual)
        self.clear_log_button.clicked.connect(self.log.clear)
        self.ascii_radio.toggled.connect(self._update_manual_hint)
        self.hex_radio.toggled.connect(self._update_manual_hint)

    def _update_manual_hint(self) -> None:
        if self.hex_radio.isChecked():
            self.manual_input.setPlaceholderText('例如：53 54 41 54（STAT）')
        else:
            self.manual_input.setPlaceholderText('例如：STAT 或 NAND（无需换行）')

    def refresh_ports(self) -> None:
        current = self.port_combo.currentData()
        self.port_combo.clear()
        try:
            from serial.tools import list_ports
        except ImportError:
            self.port_combo.addItem("\u672a\u5b89\u88c5 pyserial", "")
            return

        ports = list(list_ports.comports())
        if not ports:
            self.port_combo.addItem("\u672a\u53d1\u73b0\u4e32\u53e3", "")
            return

        for port in ports:
            label = f"{port.device} - {port.description}"
            self.port_combo.addItem(label, port.device)
            if port.device == current:
                self.port_combo.setCurrentIndex(self.port_combo.count() - 1)

    def set_connected(self, connected: bool, label: str = "") -> None:
        self._is_connected = connected
        self.open_button.setText("\u5173\u95ed\u4e32\u53e3" if connected else "\u6253\u5f00\u4e32\u53e3")
        self.connection_label.setText(label if connected else "\u672a\u8fde\u63a5")
        self.connection_label.setProperty("connected", connected)
        self.connection_label.style().unpolish(self.connection_label)
        self.connection_label.style().polish(self.connection_label)
        self.port_combo.setEnabled(not connected)
        self.baud_combo.setEnabled(not connected)
        self.refresh_button.setEnabled(not connected)

        for button in (
            self.capture_button,
            self.stop_button,
            self.stat_button,
            self.nand_health_button,
            self.clear_button,
            self.manual_send_button,
        ):
            button.setEnabled(connected)
        self.set_capture_active(self._capture_active)

    def set_capture_active(self, active: bool) -> None:
        self._capture_active = active
        for button in (self.capture_button, self.stat_button, self.nand_health_button, self.clear_button):
            button.setEnabled(self._is_connected and not active)
        self.capture_wait_input.setEnabled(not active)
        self.stat_button.setToolTip(
            "采集期间禁止查询；温压由设备在等待窗口自动上传" if active else "查询设备状态"
        )
        self.manual_send_button.setToolTip(
            "采集期间仅允许发送 STOP" if active else "发送输入内容"
        )

    def append_text(self, text: str) -> None:
        self.log.appendPlainText(text)

    def append_error(self, text: str) -> None:
        self.log.appendPlainText(f"[ERROR] {text}")

    def note_rx(self, count: int) -> None:
        self._rx_total += count
        self._update_counters()

    def note_tx(self, count: int) -> None:
        self._tx_total += count
        self._update_counters()

    def _update_counters(self) -> None:
        self.counter_label.setText(f"RX {self._rx_total} B / TX {self._tx_total} B")

    def _on_open_clicked(self) -> None:
        if self._is_connected:
            self.close_requested.emit()
            return

        port = self.port_combo.currentData()
        if not port:
            QMessageBox.warning(self, "\u4e32\u53e3", "\u8bf7\u9009\u62e9\u6709\u6548\u4e32\u53e3\u3002")
            return
        self.open_requested.emit(str(port), int(self.baud_combo.currentText()))

    def _send_command(self, command: str) -> None:
        self.command_requested.emit(command)
        self.append_text(f"> {command}")

    def _start_capture(self) -> None:
        text = self.capture_wait_input.text().strip()
        try:
            wait_ms = int(text, 10)
        except ValueError:
            QMessageBox.warning(
                self,
                "\u91c7\u96c6\u53c2\u6570",
                "\u989d\u5916\u7b49\u5f85\u65f6\u95f4\u5fc5\u987b\u662f\u6574\u6570\u6beb\u79d2\u503c\u3002",
            )
            return

        if not CAPTURE_WAIT_MIN_MS <= wait_ms <= CAPTURE_WAIT_MAX_MS:
            QMessageBox.warning(
                self,
                "\u91c7\u96c6\u53c2\u6570",
                f"\u989d\u5916\u7b49\u5f85\u65f6\u95f4\u5fc5\u987b\u5728 {CAPTURE_WAIT_MIN_MS} - "
                f"{CAPTURE_WAIT_MAX_MS} ms \u4e4b\u95f4\u3002",
            )
            return

        self.capture_requested.emit(wait_ms)
        self.append_text(f"> CAPT points=1000 wait_ms={wait_ms}")

    def _confirm_clear(self) -> None:
        result = QMessageBox.question(
            self,
            "\u6e05\u7a7a NAND",
            "\u786e\u8ba4\u6e05\u7a7a NAND \u65e5\u5fd7\u533a\uff1f\u8be5\u64cd\u4f5c\u4e0d\u53ef\u6062\u590d\u3002",
            QMessageBox.Yes | QMessageBox.No,
            QMessageBox.No,
        )
        if result == QMessageBox.Yes:
            self._send_command("CLER")

    def _send_manual(self) -> None:
        text = self.manual_input.text().strip()
        if not text:
            return

        try:
            if self.hex_radio.isChecked():
                data = parse_hex_bytes(text)
            else:
                data = text.encode("ascii")
        except (UnicodeEncodeError, ValueError) as exc:
            QMessageBox.warning(self, "\u624b\u52a8\u53d1\u9001", str(exc))
            return

        self.manual_bytes_requested.emit(data)
        if self.hex_radio.isChecked():
            shown = " ".join(f"{byte:02X}" for byte in data)
            self.append_text(f"> HEX {shown}")
        else:
            self.append_text(f"> {text}")
