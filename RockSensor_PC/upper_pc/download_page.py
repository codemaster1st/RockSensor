from __future__ import annotations

from pathlib import Path

from PySide6.QtCore import Qt, QTimer, Signal
from PySide6.QtWidgets import (
    QFileDialog,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMessageBox,
    QPlainTextEdit,
    QPushButton,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

from .data_store import SegmentKey, SegmentStore, WaveSegment
from .plot_window import PLOT_WINDOW_POINTS, select_plot_window
from .telemetry import historical_measurements
from .temperature import ThermistorConfig
from .waveform_buffer import WaveformBuffer

try:
    import pyqtgraph as pg
except ImportError:  # pragma: no cover - runtime dependency path
    pg = None


_PWR_COLUMN = 7
_TEMPERATURE_COLUMN = 8
_SAVED_FILE_COLUMN = 9


class DownloadPage(QWidget):
    start_download_requested = Signal()
    stop_download_requested = Signal()
    segments_changed = Signal()

    def __init__(
        self,
        store: SegmentStore,
        parent=None,
        *,
        temperature_config: ThermistorConfig | None = ThermistorConfig(),
    ) -> None:
        super().__init__(parent)
        self.store = store
        self._temperature_config = temperature_config
        self.start_button = QPushButton("\u5f00\u59cb\u4e0b\u8f7d")
        self.stop_button = QPushButton("\u505c\u6b62\u4e0b\u8f7d")
        self.clear_status_button = QPushButton("\u6e05\u7a7a\u72b6\u6001")
        self.clear_segments_button = QPushButton("\u6e05\u7a7a\u6570\u636e")
        self.frame_label = QLabel("\u6bb5 0 / \u70b9 0")
        self.frame_label.setObjectName("CounterLabel")
        self.download_status_label = QLabel("未下载")
        self.download_status_label.setWordWrap(True)
        self._connected = False
        self._download_state = "idle"

        self.folder_input = QLineEdit(str(Path.cwd() / "downloads"))
        self.browse_button = QPushButton("\u9009\u62e9\u6587\u4ef6\u5939")
        self.save_selected_button = QPushButton("\u4fdd\u5b58\u9009\u4e2d\u6bb5")
        self.save_all_button = QPushButton("\u4fdd\u5b58\u5168\u90e8\u6bb5")

        self.segment_table = QTableWidget(0, 10)
        self.segment_table.setHorizontalHeaderLabels(
            [
                "SEG",
                "WAVE",
                "\u5305\u8fdb\u5ea6",
                "\u70b9\u6570",
                "\u603b\u70b9\u6570",
                "CRC",
                "\u72b6\u6001",
                "PWR 电压",
                "温度",
                "\u4fdd\u5b58\u6587\u4ef6",
            ]
        )
        self.segment_table.setSelectionBehavior(QTableWidget.SelectRows)
        self.segment_table.setSelectionMode(QTableWidget.ExtendedSelection)
        self.segment_table.setEditTriggers(QTableWidget.NoEditTriggers)
        self.segment_table.verticalHeader().setVisible(False)

        self.status_log = QPlainTextEdit()
        self.status_log.setReadOnly(True)
        self.status_log.setMaximumBlockCount(1500)
        self.status_log.setFixedHeight(128)

        self.live_buffer = WaveformBuffer(max_points=20000)
        self._plots = []
        self._curves = []
        self._plot_placeholder = QLabel("\u672a\u5b89\u88c5 pyqtgraph\uff0c\u65e0\u6cd5\u663e\u793a\u5b9e\u65f6\u66f2\u7ebf\u3002")

        self._segment_rows: dict[SegmentKey, int] = {}
        self._completed_keys: set[SegmentKey] = set()
        self._download_segments = 0
        self._download_points = 0

        self._build_ui()
        self._connect_signals()
        self.set_connected(False)

        self._timer = QTimer(self)
        self._timer.setInterval(60)
        self._timer.timeout.connect(self._refresh_live_plot)
        self._timer.start()

    def _build_ui(self) -> None:
        root = QVBoxLayout(self)
        root.setContentsMargins(14, 14, 14, 14)
        root.setSpacing(10)

        controls = QGroupBox("\u4e0b\u8f7d\u63a7\u5236")
        controls_layout = QHBoxLayout(controls)
        controls_layout.setSpacing(8)
        controls_layout.addWidget(self.start_button)
        controls_layout.addWidget(self.stop_button)
        controls_layout.addWidget(self.clear_status_button)
        controls_layout.addWidget(self.clear_segments_button)
        controls_layout.addStretch(1)
        controls_layout.addWidget(self.frame_label)
        root.addWidget(controls)
        root.addWidget(self.download_status_label)

        segment_box = QGroupBox("\u5df2\u4e0b\u8f7d\u6570\u636e\u6bb5")
        segment_layout = QVBoxLayout(segment_box)
        segment_layout.addWidget(self.segment_table)
        root.addWidget(segment_box, 2)

        plots_box = QGroupBox("\u5b9e\u65f6\u6ce2\u5f62 CH1 - CH4")
        plots_layout = QGridLayout(plots_box)
        plots_layout.setSpacing(6)
        plots_layout.setContentsMargins(6, 6, 6, 6)
        if pg is None:
            plots_layout.addWidget(self._plot_placeholder, 0, 0, 1, 2)
        else:
            pg.setConfigOptions(antialias=True)
            colors = ["#1F77B4", "#2CA02C", "#F59F00", "#D62728"]
            for index in range(4):
                plot = pg.PlotWidget()
                plot.setBackground("w")
                plot.showGrid(x=True, y=True, alpha=0.24)
                plot.setMenuEnabled(False)
                plot.setMinimumHeight(130)
                plot.setXRange(1, PLOT_WINDOW_POINTS, padding=0)
                plot.setLabel("left", f"CH{index + 1}")
                plot.getAxis("left").setWidth(62)
                row, col = divmod(index, 2)
                if row == 1:
                    plot.setLabel("bottom", "Sample")
                else:
                    plot.getAxis("bottom").setStyle(showValues=False)
                curve = plot.plot(pen=pg.mkPen(colors[index], width=1.2))
                self._plots.append(plot)
                self._curves.append(curve)
                plots_layout.addWidget(plot, row, col)
            plots_layout.setColumnStretch(0, 1)
            plots_layout.setColumnStretch(1, 1)
            plots_layout.setRowStretch(0, 1)
            plots_layout.setRowStretch(1, 1)
        root.addWidget(plots_box, 2)

        save_box = QGroupBox("\u4fdd\u5b58\u5230 PC")
        save_layout = QGridLayout(save_box)
        save_layout.addWidget(QLabel("\u6587\u4ef6\u5939"), 0, 0)
        save_layout.addWidget(self.folder_input, 0, 1)
        save_layout.addWidget(self.browse_button, 0, 2)
        save_layout.addWidget(self.save_selected_button, 0, 3)
        save_layout.addWidget(self.save_all_button, 0, 4)
        save_layout.setColumnStretch(1, 1)
        root.addWidget(save_box)

        status_box = QGroupBox("\u4e0b\u4f4d\u673a\u6587\u672c\u72b6\u6001")
        status_layout = QVBoxLayout(status_box)
        status_layout.addWidget(self.status_log)
        root.addWidget(status_box)

    def _connect_signals(self) -> None:
        self.start_button.clicked.connect(self._start_download)
        self.stop_button.clicked.connect(self._stop_download)
        self.clear_status_button.clicked.connect(self.status_log.clear)
        self.clear_segments_button.clicked.connect(self._clear_segments)
        self.browse_button.clicked.connect(self._browse_folder)
        self.save_selected_button.clicked.connect(self._save_selected)
        self.save_all_button.clicked.connect(self._save_all)

    def set_connected(self, connected: bool) -> None:
        self._connected = connected
        self.set_download_state(self._download_state if connected else "disconnected")

    def set_download_state(self, state: str) -> None:
        self._download_state = state
        labels = {
            "idle": "未下载", "disconnected": "串口未连接",
            "downloading": "正在下载",
            "stop_pending": "已请求停止，等待当前段下载完成",
            "waiting_ack": "停止指令已发出，等待设备确认",
            "stop_unconfirmed": "停止未确认，仍在接收；波形继续时可再次请求停止",
            "stopped": "设备已确认停止下载",
            "completed": "下载完成", "failed": "下载异常结束",
        }
        self.download_status_label.setText(labels.get(state, "下载状态未知"))
        active = state in ("downloading", "stop_pending", "waiting_ack", "stop_unconfirmed")
        self.start_button.setEnabled(self._connected and not active)
        self.stop_button.setEnabled(self._connected and state in ("downloading", "stop_unconfirmed"))
        self.clear_segments_button.setEnabled(not active)

    def append_text(self, text: str) -> None:
        self.status_log.appendPlainText(text)

    def append_error(self, text: str) -> None:
        self.status_log.appendPlainText(f"[ERROR] {text}")

    def add_wave(self, meta: dict, channels: list[list[int]]) -> WaveSegment:
        key = (int(meta.get("seg_idx", 0)), int(meta.get("wave_id", 0)))
        packet_index = int(meta.get("packet_index", 0))
        known_segment = key in self._segment_rows
        if packet_index == 0:
            self._completed_keys.discard(key)

        segment = self.store.append_packet(meta, channels)
        self.live_buffer.append(channels)
        if not known_segment or packet_index == 0:
            self.append_text(
                "[SEG] SEG={seg} WAVE={wave} PACKETS={packets} POINTS={points}".format(
                    seg=segment.seg_idx,
                    wave=segment.wave_id,
                    packets=segment.packet_count,
                    points=segment.total_points,
                )
            )

        self._update_segment_row(segment)
        self._download_segments = len(self.store.segments())
        self._download_points = sum(item.point_count for item in self.store.segments())
        self.frame_label.setText(
            f"\u6bb5 {self._download_segments} / \u70b9 {self._download_points}"
        )
        if segment.complete and segment.key not in self._completed_keys:
            self._completed_keys.add(segment.key)
            self.append_text(
                "[DONE] SEG={seg} WAVE={wave} POINTS={points} CRC=0x{crc:04X}".format(
                    seg=segment.seg_idx,
                    wave=segment.wave_id,
                    points=segment.point_count,
                    crc=segment.data_crc,
                )
            )
        self.segments_changed.emit()
        return segment

    def refresh_segments(self) -> None:
        self.segment_table.setRowCount(0)
        self._segment_rows.clear()
        for segment in self.store.segments():
            self._update_segment_row(segment)

    def selected_segments(self) -> list[WaveSegment]:
        selected_rows = sorted({index.row() for index in self.segment_table.selectedIndexes()})
        segments = []
        for row in selected_rows:
            key = self.segment_table.item(row, 0).data(Qt.UserRole)
            segment = self.store.get(key)
            if segment is not None:
                segments.append(segment)
        return segments

    def _start_download(self) -> None:
        self.append_text("> PLAY")
        self.start_download_requested.emit()

    def _stop_download(self) -> None:
        self.stop_download_requested.emit()

    def _clear_segments(self) -> None:
        self.store.clear()
        self.live_buffer.clear()
        self.segment_table.setRowCount(0)
        self._segment_rows.clear()
        self._completed_keys.clear()
        self._download_segments = 0
        self._download_points = 0
        self.frame_label.setText("\u6bb5 0 / \u70b9 0")
        if pg is not None:
            for curve in self._curves:
                curve.setData([], [])
            for plot in self._plots:
                plot.setXRange(1, PLOT_WINDOW_POINTS, padding=0)
        self.segments_changed.emit()

    def _browse_folder(self) -> None:
        folder = QFileDialog.getExistingDirectory(
            self,
            "\u9009\u62e9\u4fdd\u5b58\u6587\u4ef6\u5939",
            self.folder_input.text() or str(Path.cwd()),
        )
        if folder:
            self.folder_input.setText(folder)

    def _save_selected(self) -> None:
        self._save_segments(self.selected_segments())

    def _save_all(self) -> None:
        self._save_segments(self.store.segments())

    def _save_segments(self, segments: list[WaveSegment]) -> None:
        if not segments:
            QMessageBox.information(self, "\u4fdd\u5b58", "\u8bf7\u5148\u9009\u62e9\u8981\u4fdd\u5b58\u7684\u6570\u636e\u6bb5\u3002")
            return

        folder = self.folder_input.text().strip()
        if not folder:
            QMessageBox.warning(self, "\u4fdd\u5b58", "\u8bf7\u5148\u9009\u62e9 PC \u6587\u4ef6\u5939\u3002")
            return

        saved_paths = []
        try:
            for segment in segments:
                path = self.store.save_csv(segment, folder)
                saved_paths.append(path)
                self._set_saved_path(segment.key, path)
        except OSError as exc:
            QMessageBox.critical(self, "\u4fdd\u5b58\u5931\u8d25", str(exc))
            return

        self.append_text(f"[SAVE] {len(saved_paths)} segment(s) -> {folder}")
        QMessageBox.information(
            self,
            "\u4fdd\u5b58\u5b8c\u6210",
            f"\u5df2\u4fdd\u5b58 {len(saved_paths)} \u4e2a\u6570\u636e\u6bb5\u3002",
        )

    def _update_segment_row(self, segment: WaveSegment) -> None:
        row = self._segment_rows.get(segment.key)
        if row is None:
            row = self.segment_table.rowCount()
            self.segment_table.insertRow(row)
            self._segment_rows[segment.key] = row

        voltage, temperature, tooltip = self._segment_tv_display(segment)
        saved_file = self.segment_table.item(row, _SAVED_FILE_COLUMN)
        values = [
            str(segment.seg_idx),
            str(segment.wave_id),
            segment.progress_text,
            str(segment.point_count),
            str(segment.total_points),
            f"0x{segment.data_crc:04X}",
            segment.status_text,
            voltage,
            temperature,
            saved_file.text() if saved_file is not None else "-",
        ]
        for col, value in enumerate(values):
            item = QTableWidgetItem(value)
            item.setTextAlignment(Qt.AlignCenter)
            if col == 0:
                item.setData(Qt.UserRole, segment.key)
            if col in (_PWR_COLUMN, _TEMPERATURE_COLUMN):
                item.setToolTip(tooltip)
            self.segment_table.setItem(row, col, item)
        self.segment_table.resizeColumnsToContents()

    def _segment_tv_display(self, segment: WaveSegment) -> tuple[str, str, str]:
        reading = segment.segment_tv
        if reading is None:
            return "无记录", "无记录", "该段无温压记录"
        attempt = f"采样尝试时间 {reading.attempt_ms} ms"
        if not reading.valid:
            return "读取失败", "读取失败", attempt
        voltage, temperature = historical_measurements(reading, self._temperature_config)
        if self._temperature_config is None:
            temperature_text = "配置错误"
        elif temperature is None:
            temperature_text = "换算无效"
        else:
            temperature_text = f"{temperature:.1f} ℃"
        return (
            f"{voltage:.2f} V",
            temperature_text,
            f"{attempt} · PWR {reading.battery_mv} mV · 温度原码 {reading.temperature_raw}",
        )

    def _set_saved_path(self, key: SegmentKey, path: Path) -> None:
        row = self._segment_rows.get(key)
        if row is None:
            return
        item = QTableWidgetItem(str(path))
        item.setTextAlignment(Qt.AlignLeft | Qt.AlignVCenter)
        self.segment_table.setItem(row, _SAVED_FILE_COLUMN, item)
        self.segment_table.resizeColumnsToContents()

    def _refresh_live_plot(self) -> None:
        if pg is None or not self._curves:
            return
        x_values, channels = self.live_buffer.snapshot()
        window = select_plot_window(x_values, channels)
        for curve, values in zip(self._curves, window.channels):
            curve.setData(window.x_values, values)
        for plot in self._plots:
            plot.setXRange(window.axis_min, window.axis_max, padding=0)
