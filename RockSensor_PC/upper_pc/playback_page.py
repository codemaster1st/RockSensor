from __future__ import annotations

from pathlib import Path

import numpy as np
from PySide6.QtCore import Qt, QTimer
from PySide6.QtWidgets import (
    QComboBox,
    QFileDialog,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QMessageBox,
    QPushButton,
    QTabWidget,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

from .data_store import WaveSegment, load_csv_file, merge_segments
from .plot_window import PLOT_WINDOW_POINTS, PlotWindow, select_plot_window
from .telemetry import historical_measurements
from .temperature import ThermistorConfig

try:
    import pyqtgraph as pg
except ImportError:  # pragma: no cover - runtime dependency path
    pg = None


class PlaybackPage(QWidget):
    def __init__(
        self,
        parent=None,
        *,
        temperature_config: ThermistorConfig | None = ThermistorConfig(),
    ) -> None:
        super().__init__(parent)
        self._temperature_config = temperature_config
        self._segments: list[WaveSegment] = []
        self._file_rows: dict[Path, int] = {}

        self.open_folder_button = QPushButton("打开文件夹")
        self.show_button = QPushButton("回放选中段")
        self.clear_list_button = QPushButton("清空列表")
        self.clear_plot_button = QPushButton("清空显示")
        self.prev_page_button = QPushButton("上一页")
        self.next_page_button = QPushButton("下一页")
        self.summary_label = QLabel("未选择数据段")
        self.summary_label.setObjectName("CounterLabel")

        self.segment_table = QTableWidget(0, 6)
        self.segment_table.setHorizontalHeaderLabels(
            ["SEG", "WAVE", "文件名", "点数", "CRC", "状态"]
        )
        self.segment_table.setSelectionBehavior(QTableWidget.SelectRows)
        self.segment_table.setSelectionMode(QTableWidget.ExtendedSelection)
        self.segment_table.setEditTriggers(QTableWidget.NoEditTriggers)
        self.segment_table.verticalHeader().setVisible(False)

        self._plots = []
        self._curves = []
        self._pending_plot: tuple[list[int], list[list[int]]] | None = None
        self._plot_data: tuple[list[int], list[list[int]]] = ([], [[], [], [], []])
        self._plot_page_index = 0
        self._plot_segment_count = 0
        self._chart_tabs = QTabWidget()
        self._history_folder = QComboBox()
        self._history_folder.setSizeAdjustPolicy(QComboBox.AdjustToMinimumContentsLengthWithIcon)
        self._history_folder.setMinimumContentsLength(20)
        self._history_status = QLabel("请先导入 CSV 文件")
        self._history_status.setWordWrap(True)
        self._history_plots = []
        self._history_curves = []

        self._build_ui()
        self._connect_signals()
        self._update_page_buttons()

        self._timer = QTimer(self)
        self._timer.setInterval(80)
        self._timer.timeout.connect(self._refresh_plot)
        self._timer.start()

    def _build_ui(self) -> None:
        root = QVBoxLayout(self)
        root.setContentsMargins(14, 14, 14, 14)
        root.setSpacing(10)

        controls = QGroupBox("回放控制")
        controls_layout = QHBoxLayout(controls)
        controls_layout.setSpacing(8)
        controls_layout.addWidget(self.open_folder_button)
        controls_layout.addWidget(self.show_button)
        controls_layout.addWidget(self.clear_list_button)
        controls_layout.addWidget(self.clear_plot_button)
        controls_layout.addWidget(self.prev_page_button)
        controls_layout.addWidget(self.next_page_button)
        controls_layout.addStretch(1)
        controls_layout.addWidget(self.summary_label)
        root.addWidget(controls)

        segment_box = QGroupBox("可回放数据段（文件导入）")
        segment_layout = QVBoxLayout(segment_box)
        segment_layout.addWidget(self.segment_table)
        root.addWidget(segment_box, 1)

        self._chart_tabs.addTab(self._build_wave_view(), "波形 CH1 - CH4")
        self._chart_tabs.addTab(self._build_history_view(), "历史温压")
        root.addWidget(self._chart_tabs, 3)

    def _build_wave_view(self) -> QWidget:
        view = QWidget()
        plots_layout = QGridLayout(view)
        plots_layout.setSpacing(6)
        plots_layout.setContentsMargins(6, 6, 6, 6)

        if pg is None:
            plots_layout.addWidget(QLabel("未安装 pyqtgraph，无法显示曲线。"), 0, 0, 1, 2)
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
                curve = plot.plot(pen=pg.mkPen(colors[index], width=1.35))
                self._plots.append(plot)
                self._curves.append(curve)
                plots_layout.addWidget(plot, row, col)
            plots_layout.setColumnStretch(0, 1)
            plots_layout.setColumnStretch(1, 1)
            plots_layout.setRowStretch(0, 1)
            plots_layout.setRowStretch(1, 1)

        return view

    def _build_history_view(self) -> QWidget:
        view = QWidget()
        layout = QVBoxLayout(view)
        layout.setContentsMargins(6, 6, 6, 6)
        controls = QHBoxLayout()
        controls.addWidget(QLabel("CSV 文件夹"))
        controls.addWidget(self._history_folder, 1)
        layout.addLayout(controls)
        layout.addWidget(self._history_status)
        if pg is not None:
            for label, units, color in (("PWR", "V", "#2F6FAD"), ("温度", "°C", "#BA4A24")):
                plot = pg.PlotWidget()
                plot.setBackground("w")
                plot.showGrid(x=True, y=True, alpha=0.24)
                plot.setMenuEnabled(False)
                plot.setMinimumHeight(130)
                plot.setLabel("left", label, units=units)
                plot.getAxis("left").setWidth(74)
                plot.getAxis("left").enableAutoSIPrefix(False)
                plot.getAxis("bottom").enableAutoSIPrefix(False)
                curve = plot.plot(
                    pen=pg.mkPen(color, width=1.4),
                    symbol="o",
                    symbolSize=7,
                    symbolPen=None,
                    symbolBrush=color,
                )
                curve.sigPointsClicked.connect(self._show_history_segment)
                self._history_plots.append(plot)
                self._history_curves.append(curve)
                layout.addWidget(plot, 1)
            pwr_plot, temperature_plot = self._history_plots
            pwr_plot.getAxis("bottom").setStyle(showValues=False)
            temperature_plot.setLabel("bottom", "段编号（SEG）")
            temperature_plot.setXLink(pwr_plot)
        else:
            layout.addWidget(QLabel("未安装 pyqtgraph，无法显示曲线。"), 1)
        return view

    def _connect_signals(self) -> None:
        self.open_folder_button.clicked.connect(self._open_folder)
        self.show_button.clicked.connect(self.show_selected_segments)
        self.clear_list_button.clicked.connect(self._clear_list)
        self.clear_plot_button.clicked.connect(self.clear_plot)
        self.prev_page_button.clicked.connect(self._show_previous_page)
        self.next_page_button.clicked.connect(self._show_next_page)
        self._chart_tabs.currentChanged.connect(self._change_chart)
        self._history_folder.currentIndexChanged.connect(self._refresh_history)

    def _open_folder(self) -> None:
        folder = QFileDialog.getExistingDirectory(
            self, "选择包含 CSV 文件的文件夹", str(Path.cwd())
        )
        if not folder:
            return
        folder_path = Path(folder).resolve()
        csv_files = sorted(folder_path.glob("*.csv"))
        if not csv_files:
            QMessageBox.information(self, "导入", "所选文件夹中没有找到 CSV 文件。")
            return

        loaded = 0
        errors: list[str] = []
        for csv_path in csv_files:
            try:
                segment = load_csv_file(csv_path)
                self._put_file(csv_path, segment)
                loaded += 1
            except Exception as exc:
                errors.append(f"{csv_path.name}: {exc}")

        if loaded:
            self.segment_table.resizeColumnsToContents()
            folder_index = self._history_folder.findData(str(folder_path))
            if folder_index < 0:
                folder_index = self._history_folder.count()
                self._history_folder.addItem(str(folder_path), str(folder_path))
            self._history_folder.setCurrentIndex(folder_index)
            self._refresh_history()

        if errors:
            detail = "\n".join(errors)
            QMessageBox.warning(
                self,
                "导入完成",
                f"成功导入 {loaded} 个文件。\n\n以下文件导入失败：\n{detail}",
            )
        else:
            QMessageBox.information(
                self, "导入完成", f"成功导入 {loaded} 个文件。"
            )

    def _put_file(self, path: Path, segment: WaveSegment) -> None:
        row = self._file_rows.get(path)
        if row is None:
            row = len(self._segments)
            self._file_rows[path] = row
            self._segments.append(segment)
            self.segment_table.insertRow(row)
        else:
            self._segments[row] = segment
        values = [
            str(segment.seg_idx),
            str(segment.wave_id),
            path.name,
            str(segment.point_count),
            f"0x{segment.data_crc:04X}",
            "已导入",
        ]
        for col, value in enumerate(values):
            item = QTableWidgetItem(value)
            item.setTextAlignment(
                Qt.AlignLeft | Qt.AlignVCenter if col == 2 else Qt.AlignCenter
            )
            if col == 2:
                item.setToolTip(str(path))
            self.segment_table.setItem(row, col, item)

    def _clear_list(self) -> None:
        self._segments.clear()
        self._file_rows.clear()
        self.segment_table.setRowCount(0)
        self._history_folder.clear()
        self.clear_plot()

    def show_selected_segments(self) -> None:
        segments = self.selected_segments()
        if not segments:
            self.summary_label.setText("未选择数据段")
            return
        x_values, channels = merge_segments(segments)
        self._plot_data = (x_values, channels)
        self._plot_page_index = 0
        self._plot_segment_count = len(segments)
        self._pending_plot = (x_values, channels)
        self._chart_tabs.setCurrentIndex(0)
        self._update_summary()

    def clear_plot(self) -> None:
        self._plot_data = ([], [[], [], [], []])
        self._plot_page_index = 0
        self._plot_segment_count = 0
        self._pending_plot = ([], [[], [], [], []])
        self.summary_label.setText("未选择数据段")
        self._update_page_buttons()

    def selected_segments(self) -> list[WaveSegment]:
        rows = sorted(index.row() for index in self.segment_table.selectionModel().selectedRows())
        return [self._segments[row] for row in rows]

    def _change_chart(self, index: int) -> None:
        waveform_controls = (
            self.prev_page_button, self.next_page_button, self.clear_plot_button, self.summary_label
        )
        for widget in waveform_controls:
            widget.setVisible(index == 0)
        if index == 1:
            self._refresh_history()

    def _refresh_history(self) -> None:
        folder = self._history_folder.currentData()
        rows_by_segment: dict[int, int] = {}
        repeated_segments = False
        for path, row in self._file_rows.items():
            if str(path.parent) != folder:
                continue
            segment = self._segments[row]
            if not 0 <= segment.seg_idx <= 0xFFFFFFFF:
                continue
            previous = rows_by_segment.get(segment.seg_idx)
            if previous is not None:
                repeated_segments = True
                if self._segments[previous].wave_id > segment.wave_id:
                    continue
            rows_by_segment[segment.seg_idx] = row

        voltage_points = []
        temperature_points = []
        for seg_idx, row in sorted(rows_by_segment.items()):
            voltage, temperature = historical_measurements(
                self._segments[row].segment_tv, self._temperature_config
            )
            if voltage is not None:
                voltage_points.append((seg_idx, voltage, row))
            if temperature is not None:
                temperature_points.append((seg_idx, temperature, row))

        for curve, points in zip(self._history_curves, (voltage_points, temperature_points)):
            if not points:
                curve.clear()
                continue
            indices, values, rows = zip(*points)
            # No interpolation over missing segments or unavailable measurements.
            connect = np.append(np.diff(indices) == 1, False)
            curve.setData(x=np.asarray(indices), y=np.asarray(values), data=rows, connect=connect)

        if self._history_plots:
            pwr_plot = self._history_plots[0]
            if rows_by_segment:
                first, last = min(rows_by_segment), max(rows_by_segment)
                pwr_plot.setXRange(first - 0.5, last + 0.5, padding=0)
            else:
                pwr_plot.setXRange(0, 1, padding=0)
            for plot in self._history_plots:
                plot.enableAutoRange(x=False, y=True)

        count = len(rows_by_segment)
        if not count:
            self._history_status.setText("请先导入 CSV 文件")
            return
        status = f"有效段：PWR {len(voltage_points)}/{count} · 温度 {len(temperature_points)}/{count}"
        if voltage_points or temperature_points:
            status += " · 点击点位回放该段"
        if self._temperature_config is None:
            status += " · 温度换算配置错误"
        if repeated_segments:
            status += " · 同一 SEG 显示最大 WAVE 编号对应的记录"
        self._history_status.setText(status)

    def _show_history_segment(self, _curve, points, _event) -> None:
        if not points:
            return
        row = points[0].data()
        self.segment_table.setCurrentCell(row, 0)
        self.segment_table.selectRow(row)
        self.segment_table.scrollToItem(self.segment_table.item(row, 0))
        self.show_selected_segments()

    def _refresh_plot(self) -> None:
        if pg is None or self._pending_plot is None:
            return
        x_values, channels = self._pending_plot
        window = select_plot_window(x_values, channels, self._plot_page_index)
        self._plot_page_index = window.page_index
        self._draw_window(window)
        self._update_page_buttons(window)
        self._update_summary(window)
        self._pending_plot = None

    def _show_previous_page(self) -> None:
        if not self._plot_data[0] or self._plot_page_index <= 0:
            return
        self._plot_page_index -= 1
        self._pending_plot = self._plot_data
        self._update_summary()

    def _show_next_page(self) -> None:
        if not self._plot_data[0]:
            return
        window = select_plot_window(*self._plot_data, self._plot_page_index)
        if self._plot_page_index >= window.page_count - 1:
            return
        self._plot_page_index += 1
        self._pending_plot = self._plot_data
        self._update_summary()

    def _draw_window(self, window: PlotWindow) -> None:
        for curve, values in zip(self._curves, window.channels):
            curve.setData(window.x_values, values)
        for plot in self._plots:
            plot.setXRange(window.axis_min, window.axis_max, padding=0)

    def _update_page_buttons(self, window: PlotWindow | None = None) -> None:
        if window is None:
            window = select_plot_window(*self._plot_data, self._plot_page_index)
        has_data = bool(self._plot_data[0])
        self.prev_page_button.setEnabled(has_data and window.page_index > 0)
        self.next_page_button.setEnabled(
            has_data and window.page_index < window.page_count - 1
        )

    def _update_summary(self, window: PlotWindow | None = None) -> None:
        if window is None:
            window = select_plot_window(*self._plot_data, self._plot_page_index)
        if window.total_points == 0:
            self.summary_label.setText("未选择数据段")
            return
        self.summary_label.setText(
            f"已选 {self._plot_segment_count} 段 / {window.total_points} 点 "
            f"/ 第 {window.page_index + 1}/{window.page_count} 页 "
            f"({window.axis_min}-{window.axis_max})"
        )
