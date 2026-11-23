from __future__ import annotations

from pathlib import Path

from PySide6.QtCore import Qt, QTimer
from PySide6.QtWidgets import (
    QFileDialog,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QMessageBox,
    QPushButton,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

from .data_store import SegmentKey, SegmentStore, WaveSegment, load_csv_file, merge_segments
from .plot_window import PLOT_WINDOW_POINTS, PlotWindow, select_plot_window

try:
    import pyqtgraph as pg
except ImportError:  # pragma: no cover - runtime dependency path
    pg = None


class PlaybackPage(QWidget):
    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self._store = SegmentStore()
        self._file_names: dict[SegmentKey, str] = {}
        self._import_counter = 0

        self.open_folder_button = QPushButton("打开文件夹")
        self.show_button = QPushButton("回放选中段")
        self.clear_list_button = QPushButton("清空列表")
        self.clear_plot_button = QPushButton("清空显示")
        self.prev_page_button = QPushButton("上一页")
        self.next_page_button = QPushButton("下一页")
        self.summary_label = QLabel("未选择数据段")
        self.summary_label.setObjectName("CounterLabel")

        self.segment_table = QTableWidget(0, 5)
        self.segment_table.setHorizontalHeaderLabels(
            ["#", "文件名", "点数", "CRC", "状态"]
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
        self._plot_placeholder = QLabel("未安装 pyqtgraph，无法显示曲线。")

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

        plots_box = QGroupBox("CH1 - CH4")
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
                curve = plot.plot(pen=pg.mkPen(colors[index], width=1.35))
                self._plots.append(plot)
                self._curves.append(curve)
                plots_layout.addWidget(plot, row, col)
            plots_layout.setColumnStretch(0, 1)
            plots_layout.setColumnStretch(1, 1)
            plots_layout.setRowStretch(0, 1)
            plots_layout.setRowStretch(1, 1)

        root.addWidget(plots_box, 3)

    def _connect_signals(self) -> None:
        self.open_folder_button.clicked.connect(self._open_folder)
        self.show_button.clicked.connect(self.show_selected_segments)
        self.clear_list_button.clicked.connect(self._clear_list)
        self.clear_plot_button.clicked.connect(self.clear_plot)
        self.prev_page_button.clicked.connect(self._show_previous_page)
        self.next_page_button.clicked.connect(self._show_next_page)

    def _open_folder(self) -> None:
        folder = QFileDialog.getExistingDirectory(
            self, "选择包含 CSV 文件的文件夹", str(Path.cwd())
        )
        if not folder:
            return
        csv_files = sorted(Path(folder).glob("*.csv"))
        if not csv_files:
            QMessageBox.information(self, "导入", "所选文件夹中没有找到 CSV 文件。")
            return

        loaded = 0
        errors: list[str] = []
        for csv_path in csv_files:
            try:
                segment = load_csv_file(csv_path)
                segment.seg_idx = self._import_counter
                segment.wave_id = 0
                self._import_counter += 1
                self._store.add_segment(segment)
                self._file_names[segment.key] = csv_path.name
                self._append_row(segment)
                loaded += 1
            except Exception as exc:
                errors.append(f"{csv_path.name}: {exc}")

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

    def _append_row(self, segment: WaveSegment) -> None:
        row = self.segment_table.rowCount()
        self.segment_table.insertRow(row)
        filename = self._file_names.get(segment.key, "-")
        values = [
            str(segment.seg_idx),
            filename,
            str(segment.point_count),
            f"0x{segment.data_crc:04X}",
            "已导入",
        ]
        for col, value in enumerate(values):
            item = QTableWidgetItem(value)
            item.setTextAlignment(
                Qt.AlignLeft | Qt.AlignVCenter if col == 1 else Qt.AlignCenter
            )
            if col == 0:
                item.setData(Qt.UserRole, segment.key)
            self.segment_table.setItem(row, col, item)
        self.segment_table.resizeColumnsToContents()

    def _clear_list(self) -> None:
        self._store.clear()
        self._file_names.clear()
        self.segment_table.setRowCount(0)
        self.clear_plot()
        self.summary_label.setText("未选择数据段")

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
        self._update_summary()

    def clear_plot(self) -> None:
        self._plot_data = ([], [[], [], [], []])
        self._plot_page_index = 0
        self._plot_segment_count = 0
        self._pending_plot = ([], [[], [], [], []])
        self.summary_label.setText("未选择数据段")
        self._update_page_buttons()

    def selected_segments(self) -> list[WaveSegment]:
        segments = []
        for key in self._selected_keys():
            segment = self._store.get(key)
            if segment is not None:
                segments.append(segment)
        return segments

    def _selected_keys(self) -> list[SegmentKey]:
        keys: list[SegmentKey] = []
        rows = sorted({index.row() for index in self.segment_table.selectedIndexes()})
        for row in rows:
            item = self.segment_table.item(row, 0)
            if item is not None:
                keys.append(item.data(Qt.UserRole))
        return keys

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
