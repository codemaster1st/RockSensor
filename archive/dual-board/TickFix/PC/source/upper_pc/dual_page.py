"""Dual-board download and replay on the existing V3 serial worker."""
from __future__ import annotations

import csv
from pathlib import Path
import re
import sys

import numpy as np
import pyqtgraph as pg
from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QAbstractItemView, QCheckBox, QComboBox, QDoubleSpinBox, QFileDialog, QHBoxLayout,
    QHeaderView, QLabel, QLineEdit, QPushButton, QSplitter, QStackedWidget,
    QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget, QSizePolicy,
)
from .dual_data import RATE, load_pair, timing, timing_stats
from .temperature import convert_temperature

BLUE, ORANGE = "#1765b1", "#ca580e"
ERRORS = ("正常", "配置或存储扫描异常", "SYNC 引脚异常", "同步脉冲超时或宽度异常",
          "同步期间 DRDY 仍有活动", "首帧超时或时序异常", "DRDY 计数异常", "帧间隔异常",
          "SPI 接收异常", "V2 应答超时", "板间应答不匹配", "状态不允许", "存储空间不足",
          "NAND 写入失败", "找不到完整记录", "两板记录不匹配", "波形 CRC 失败",
          "A/B 提交状态异常", "串口发送失败", "从板等待超时")


def line(parent, *widgets):
    box = QHBoxLayout()
    for w in widgets:
        if w is None:
            box.addStretch()
        else:
            box.addWidget(w)
    parent.addLayout(box)


def graph(y, x=""):
    w = pg.PlotWidget(background="w")
    w.showGrid(x=True, y=True, alpha=0.14)
    w.setLabel("left", y, color="#344963")
    if x:
        w.setLabel("bottom", x, color="#344963")
    else:
        w.hideAxis("bottom")
    w.getAxis("left").setWidth(78)
    w.setMinimumSize(100, 48)
    w.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Expanding)
    return w


def fmt(value):
    return "—" if value is None else f"{value:+.3f}"


class DualPage(QWidget):
    command = Signal(str)
    capture = Signal()
    problem = Signal(str)

    def __init__(self, config=None):
        super().__init__()
        self.config = config
        root = Path(sys.executable).parent if getattr(sys, "frozen", False) else Path(__file__).resolve().parents[1]
        self.folder = root / "dual_downloads"
        self.groups = {}  # Run -> seq -> (file, timing). Keep only selected raw arrays in RAM.
        self.current = None
        self.failed_saves = 0
        self.received = 0
        self.last_link = {}
        layout = QVBoxLayout(self)
        layout.setSpacing(6)
        self.setStyleSheet("""
            QPushButton { padding: 2px 9px; min-height: 27px; }
            QPushButton#primary:enabled { background:#145ca6; border:1px solid #145ca6; color:white; }
            QPushButton#primary:hover { background:#08427b; }
            QComboBox, QLineEdit, QDoubleSpinBox { min-height:26px; }
            QDoubleSpinBox { background:white; border:1px solid #b6c5d8; border-radius:4px; padding:3px; }
            QTableWidget { border:1px solid #dee5ed; border-radius:5px; alternate-background-color:#f5f8fb; }
            QTableWidget::item:selected { color:#104a84; background:#dbeafe; }
            QHeaderView::section { padding:5px 2px; }
            QCheckBox { color:#2b445f; }
        """)
        self.probe = QPushButton("查询双板")
        self.start = QPushButton("开始双板采集")
        self.stop = QPushButton("停止采集")
        self.latest = QPushButton("下载最近一批")
        self.latest.setObjectName("primary")
        self.all_pairs = QPushButton("下载全部双板")
        self.cancel = QPushButton("停止下载")
        self.state = QLabel("请先在串口通信页连接 V3")
        self.state.setStyleSheet("font-weight:600;color:#225384;")
        self.state.setMinimumWidth(70)
        self.state.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Preferred)
        self.state.setWordWrap(True)
        self.start.setToolTip("沿用串口通信页的段间等待时间")
        line(layout, self.probe, self.start, self.stop, self.latest, self.all_pairs, self.cancel, self.state)
        self.start.clicked.connect(self.capture.emit)
        for button, cmd in ((self.probe, "STAT"), (self.stop, "STOP"), (self.latest, "DLST"),
                            (self.all_pairs, "DPLY"), (self.cancel, "PSTP")):
            button.clicked.connect(lambda checked=False, c=cmd: self.command.emit(c))
        self.directory = QLineEdit(str(self.folder))
        self.directory.setReadOnly(True)
        self.choose = QPushButton("更换目录")
        self.open = QPushButton("打开双板 CSV")
        self.export = QPushButton("导出时差表")
        self.choose.clicked.connect(self._choose)
        self.open.clicked.connect(self._open)
        self.export.clicked.connect(self._export)
        line(layout, QLabel("自动保存"), self.directory, self.choose, self.open, self.export)
        self.run = QComboBox()
        self.run.setMinimumWidth(134)
        self.run.setPlaceholderText("等待双板数据")
        self.left = QComboBox()
        self.right = QComboBox()
        for box, board, color in ((self.left, 3, BLUE), (self.right, 2, ORANGE)):
            box.addItems([f"V{board} · CH{i}" for i in range(1, 5)])
            box.setStyleSheet(f"QComboBox {{color:{color};font-weight:600;}}")
            box.setMinimumWidth(111)
        self.freq = QDoubleSpinBox()
        self.freq.setRange(1, int(RATE/2))
        self.freq.setDecimals(2)
        self.freq.setValue(1000)
        self.freq.setSuffix(" Hz")
        self.freq.setKeyboardTracking(False)
        self.freq.setToolTip("输入信号发生器频率。单频相位法只能测得一个周期内的相对时差。")
        self.mode = QComboBox()
        self.mode.addItems(["所选通道叠加", "八通道同步回放"])
        self.norm = QCheckBox("归一化")
        self.norm.setChecked(True)
        line(layout, QLabel("批次"), self.run, self.left, self.right, QLabel("正弦频率"), self.freq,
             None, self.mode, self.norm)
        self.stats = QLabel("选择同源正弦波的两个通道，输入信号发生器的实际频率。")
        self.stats.setStyleSheet("background:#e6effa;color:#144878;border-radius:5px;padding:7px;font-weight:600;")
        layout.addWidget(self.stats)
        split = QSplitter(Qt.Horizontal)
        self.table = QTableWidget(0, 4)
        self.table.setHorizontalHeaderLabels(["段号", "时差 µs", "变化 µs", "拟合度"])
        self.table.horizontalHeader().setSectionResizeMode(QHeaderView.Stretch)
        self.table.horizontalHeaderItem(2).setToolTip("后 500 点时差减前 500 点时差，按周期折返")
        self.table.setSelectionBehavior(QAbstractItemView.SelectRows)
        self.table.setSelectionMode(QAbstractItemView.SingleSelection)
        self.table.setEditTriggers(QAbstractItemView.NoEditTriggers)
        self.table.setAlternatingRowColors(True)
        self.table.setShowGrid(False)
        self.table.verticalHeader().hide()
        self.table.setMinimumWidth(260)
        split.addWidget(self.table)
        right = QWidget()
        plots = QVBoxLayout(right)
        plots.setContentsMargins(5, 0, 0, 0)
        self.detail = QLabel("每段每通道 1000 点   ·   V3 蓝色   /   V2 橙色")
        self.detail.setStyleSheet("font-weight:600;color:#233c5b;")
        self.detail.setMinimumWidth(80)
        self.detail.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Preferred)
        self.detail.setWordWrap(True)
        reset = QPushButton("复位视图")
        reset.setMaximumWidth(92)
        line(plots, self.detail, reset)
        self.stack = QStackedWidget()
        self.primary = graph("归一化", "采样点")
        self.stack.addWidget(self.primary)
        self.quad = QWidget()
        group = QVBoxLayout(self.quad)
        group.setContentsMargins(0, 0, 0, 0)
        group.setSpacing(1)
        self.four = [graph(f"CH{i+1}", "采样点" if i == 3 else "") for i in range(4)]
        for i, plot in enumerate(self.four):
            if i != 3:
                plot.setXLink(self.four[3])
            group.addWidget(plot, 4 if i == 3 else 3)
        self.stack.addWidget(self.quad)
        plots.addWidget(self.stack, 3)
        self.trend = graph("时差 µs", "批次内段号  ·  点击圆点查看波形")
        self.dots = self.trend.plot([], [], pen=None, symbol="o", symbolSize=8,
                                    symbolPen=None, symbolBrush=BLUE, clickable=True)
        self.marker = pg.InfiniteLine(angle=90, movable=False, pen=pg.mkPen(ORANGE, width=1.5))
        self.trend.addItem(self.marker, ignoreBounds=True)
        self.marker.hide()
        self.dots.sigPointsClicked.connect(self._pick)
        plots.addWidget(self.trend, 1)
        split.addWidget(right)
        split.setSizes([290, 875])
        split.setStretchFactor(1, 1)
        layout.addWidget(split, 1)
        self.note = QLabel("正值表示 V2 滞后。结果包含模拟前端相移，同频正弦无法区分相差的整周期数。")
        self.note.setStyleSheet("color:#466078;padding:2px;")
        layout.addWidget(self.note)
        self.table.currentCellChanged.connect(self._select)
        self.run.currentIndexChanged.connect(self._recalc)
        self.left.currentIndexChanged.connect(self._recalc)
        self.right.currentIndexChanged.connect(self._recalc)
        self.freq.valueChanged.connect(self._recalc)
        self.mode.currentIndexChanged.connect(self._render)
        self.norm.toggled.connect(self._render)
        reset.clicked.connect(self.reset_view)
        self.set_controls(False, False, False)

    def set_controls(self, connected, capturing, downloading):
        for b in (self.probe, self.start, self.latest, self.all_pairs):
            b.setEnabled(connected and not capturing and not downloading)
        self.stop.setEnabled(connected and not downloading)
        self.cancel.setEnabled(connected and downloading)
        for b in (self.open, self.choose):
            b.setEnabled(not downloading)
        if not connected:
            self.state.setText("离线回放  ·  连接 V3 可采集")
        elif capturing:
            self.state.setText("双板采集中，停采后等写入完成")
        elif self.state.text().startswith("离线"):
            self.state.setText("V3 串口已连接，请查询双板")

    def begin(self):
        self.failed_saves = self.received = 0
        self.state.setText("正在读取两板 NAND…")

    def status(self, text):
        if text.startswith("DUAL LINK="):
            fields = {k: int(v, 16) for k, v in re.findall(r"(\w+)=([0-9A-F]{8})", text)}
            self.last_link = fields
            if fields.get("LINK") == 0:
                state = "空闲" if fields.get("V2_STATE") == 0 else str(fields.get("V2_STATE"))
                text = f"板间通信正常  ·  V2 {state}  ·  已提交 {fields.get('SAVED', 0)} 段"
                if fields.get("V2_ERR") or fields.get("ERR"):
                    text = f"采集错误码   V3 {fields.get('ERR',0):02X}   /   V2 {fields.get('V2_ERR',0):02X}"
            else:
                text = "板间通信异常，请查看串口日志"
        elif text.startswith("SYNC RUN2="):
            fields = {k: int(v, 16) for k, v in re.findall(r"(\w+)=([0-9A-F]{8})", text)}
            link = self.last_link
            if link.get("LINK") != 0 or link.get("ERR") or link.get("V2_ERR"):
                return
            if link.get("RUN") != fields.get("RUN2") or link.get("SAVED") != fields.get("SAVED2"):
                text = "两板当前批次或提交数不一致，请查串口日志"
            elif link.get("SAVED", 0):
                text = (f"两板各存 {link['SAVED']} 段   ·   末段 DRDY  "
                        f"{fields.get('E3','—')} / {fields.get('E2','—')}")
            else:
                return
        elif text.startswith(("ERR DUAL CODE=", "ERR DPLY CODE=")):
            code = re.search(r"CODE=([0-9A-F]{8})", text)
            if code and int(code[1], 16) < len(ERRORS):
                val = int(code[1], 16)
                text = f"异常  0x{val:02X}  {ERRORS[val]}，详见串口日志"
        elif text.startswith("DUAL DONE"):
            text = f"保存完成  ·  本批 {int(text[-8:], 16)} 段" if re.search(r"SAVED=[0-9A-F]{8}$", text) else text
        elif text.startswith("DUAL SENT="):
            tail = re.search(r"SKIPPED=([0-9A-F]{8})$", text)
            skips = int(tail[1], 16) if tail else 0
            text = f"已接收 {self.received} 段，保存失败 {self.failed_saves} 段"
            if skips:
                text += f"，跳过 {skips} 段旧数据或异常记录"
            if self.failed_saves:
                text += "，请更换目录再下载"
        elif text == "ACK PSTP":
            text = f"已停止，收到 {self.received} 段，保存失败 {self.failed_saves} 段"
        elif text == "ACK STOP":
            text = "正在完成最后一对写入…"
        elif text == "ACK STOP DONE" and self.state.text().startswith("正在完成"):
            text = "已停止采集"
        elif not text.startswith(("ERR ", "异常")):
            return
        self.state.setText(text)
        self.state.setToolTip(text)

    def _choose(self):
        folder = QFileDialog.getExistingDirectory(self, "保存双板 CSV 的文件夹", str(self.folder))
        if folder:
            self.folder = Path(folder)
            self.directory.setText(folder)

    def _open(self):
        files, _ = QFileDialog.getOpenFileNames(self, "可多选双板记录", str(self.folder), "双板记录 (*.csv)")
        if files:
            self.open_files([Path(f) for f in files])

    def open_files(self, files):
        errors = 0
        latest = None
        for path in sorted(files):
            try:
                seg = load_pair(path)
                latest = self._insert(seg, path)
            except (ValueError, OSError, csv.Error, OverflowError) as e:
                self.problem.emit(f"{path.name}  {e}")
                errors += 1
        if latest is not None:
            self.show_group(latest)
        self.state.setText(f"已打开 {len(files)-errors} 段，未通过校验 {errors} 段")

    def add_segment(self, seg):
        self.received += 1
        try:
            path = seg.save(self.folder)
            key = self._insert(seg, path)
            if (self.run.currentData() != key or self.table.rowCount() != len(self.groups[key])-1
                    or seg.meta["seq"] != max(self.groups[key])):
                self.show_group(key, seg.meta["seq"])
            else:
                self._row(seg.meta["seq"], self.groups[key][seg.meta["seq"]][1])
                self.table.selectRow(self.table.rowCount()-1)
                self._summarize()
            self.state.setText(f"已接收 {self.received} 段，保存失败 {self.failed_saves} 段")
        except (ValueError, OSError, csv.Error, OverflowError) as e:
            self.failed_saves += 1
            self.problem.emit(f"双板 CSV 未保存或无法载入，请更换目录重试。{e}")

    def _compute(self, seg):
        return timing(seg, self.left.currentIndex(), self.right.currentIndex(), self.freq.value())

    def _insert(self, seg, path):
        m = seg.meta
        key = (m["run"], m["seg3"]-m["seq"], m["seg2"]-m["seq"])
        group = self.groups.setdefault(key, {})
        if m["seq"] in group and group[m["seq"]][0] != path and group[m["seq"]][0].exists():
            old = load_pair(group[m["seq"]][0])
            if old.meta != m or not np.array_equal(old.samples, seg.samples):
                raise ValueError("同一批次存在冲突段，拒绝覆盖")
        group[m["seq"]] = path, self._compute(seg)
        return key

    def show_group(self, key, seq=None):
        self.run.blockSignals(True)
        keys = list(self.groups)
        for k in keys[self.run.count():]:
            self.run.addItem(f"{k[0]:08X}", k)
        self.run.setCurrentIndex(keys.index(key))
        self.run.blockSignals(False)
        self._rebuild(seq=seq, recompute=True)

    def _recalc(self, *_):
        # Other batches are recomputed when selected.
        self._rebuild(recompute=True)

    def _rebuild(self, seq=None, recompute=True):
        key = self.run.currentData()
        if key is None:
            return
        if seq is None and self.current is not None:
            seq = self.current.meta["seq"]
        self.table.blockSignals(True)
        self.table.setRowCount(0)
        group = self.groups[key]
        select = 0
        for i, k in enumerate(sorted(group)):
            path, result = group[k]
            if recompute:
                try:
                    result = self._compute(load_pair(path))
                except (ValueError, OSError, csv.Error, OverflowError):
                    result = None
                group[k] = path, result
            if k == seq:
                select = i
            self._row(k, result)
        self.table.blockSignals(False)
        self.table.selectRow(select)
        self._summarize()

    def _row(self, seq, t):
        row = self.table.rowCount()
        self.table.insertRow(row)
        values = (str(seq), fmt(t.delay_us), fmt(t.delta_us), f"{t.quality:.1%}") if t else (str(seq), "—", "—", "文件异常")
        for col, value in enumerate(values):
            item = QTableWidgetItem(value)
            item.setTextAlignment(Qt.AlignCenter)
            item.setToolTip(t.reason if t else "请检查原始文件")
            self.table.setItem(row, col, item)

    def _summarize(self):
        group = self.groups[self.run.currentData()]
        valid = [(k, t.delay_us) for k, (p, t) in sorted(group.items()) if t and t.delay_us is not None]
        x = [k for k, v in valid]
        y = [v for k, v in valid]
        self.dots.setData(x, y)
        self.trend.enableAutoRange()
        stat = timing_stats(y, self.freq.value())
        title = f"本批有效 {len(y)} / {len(group)} 段    "
        if stat is None:
            title += "暂无可靠时差。请检查是否为同源正弦、通道与频率是否匹配。"
        else:
            title += f"平均时差 {stat[0]:+.3f} µs      标准差 {stat[1]:.3f} µs      峰峰值 {stat[2]:.3f} µs"
        self.stats.setText(title)

    def _pick(self, item, points, *_):
        if points:
            rows = self.table.findItems(str(round(points[0].pos().x())), Qt.MatchExactly)
            if rows:
                self.table.selectRow(rows[0].row())

    def _select(self, row, *_):
        if row < 0:
            return
        k = int(self.table.item(row, 0).text())
        path, t = self.groups[self.run.currentData()][k]
        self.current = None
        try:
            self.current = load_pair(path)
        except (ValueError, OSError, csv.Error, OverflowError) as e:
            self.detail.setText(f"文件异常  {e}")
            self._render()
            return
        m = self.current.meta
        t = t or self._compute(self.current)
        tv = "V3 温压缺测"
        if m["tv_valid"]:
            temp = convert_temperature(m["temp_raw"], self.config)
            deg = f"{temp.temperature_c:.1f} °C" if temp.valid else f"温度原码 {m['temp_raw']}"
            tv = f"{m['pwr_mv']/1000:.3f} V  ·  {deg}"
        desc = f"段 {k}   |   V3 #{m['seg3']}   V2 #{m['seg2']}   |   {tv}   |   "
        desc += t.reason or f"前半 {fmt(t.head_us)}   后半 {fmt(t.tail_us)} µs"
        self.detail.setText(desc)
        self.detail.setToolTip(f"{desc}\n{path}\n首个保留点计数 V3 {m['first3']}  /  V2 {m['first2']}"
                               f"\n999 点间隔计数 V3 {m['span3']}  /  V2 {m['span2']}")
        self.marker.setValue(k)
        self.marker.show()
        self._render()

    def _render(self, *_):
        all_channels = self.mode.currentIndex()
        self.stack.setCurrentIndex(all_channels)
        for w in [self.primary, *self.four]:
            w.clear()
        if self.current is None:
            return
        self.primary.setLabel("left", "归一化" if self.norm.isChecked() else "ADC 原码")
        for i, w in enumerate(self.four if all_channels else [self.primary]):
            ch3, ch2 = (i, i) if all_channels else (self.left.currentIndex(), self.right.currentIndex())
            for c, color in ((ch3, BLUE), (ch2+4, ORANGE)):
                v = self.current.samples[:, c].astype(float)
                if self.norm.isChecked():
                    v -= v.mean()
                    v /= max(1.0, np.abs(v).max())
                w.plot(v, pen=pg.mkPen(color, width=1.6))
            w.enableAutoRange(axis="y")

    def reset_view(self):
        for w in [self.primary, *self.four, self.trend]:
            w.enableAutoRange()

    def _export(self):
        key = self.run.currentData()
        if key is None:
            self.problem.emit("请先选择双板数据")
            return
        name, _ = QFileDialog.getSaveFileName(self, "导出当前批次时差", str(self.folder/f"delay_{key[0]:08X}.csv"), "CSV (*.csv)")
        if name:
            try:
                self.export_to(Path(name))
                self.state.setText("已导出当前批次时差表")
            except (ValueError, OSError) as e:
                self.problem.emit(str(e))

    def export_to(self, path):
        key = self.run.currentData()
        group = self.groups[key]
        if any(p.resolve() == path.resolve() for g in self.groups.values() for p, t in g.values()):
            raise ValueError("请选择其他文件名，以免覆盖原始波形")
        with path.open("w", encoding="utf-8-sig", newline="") as f:
            w = csv.writer(f)
            w.writerow(["run_hex", "seq", "seg3", "seg2", "V3_CH", "V2_CH", "Hz", "nominal_samples_per_s",
                        "V2_lag_us", "first_half_us", "second_half_us", "delta_us", "min_R2", "reason", "source"])
            for k, (p, t) in sorted(group.items()):
                w.writerow([f"{key[0]:08X}", k, key[1]+k, key[2]+k, self.left.currentIndex()+1,
                            self.right.currentIndex()+1, self.freq.value(), RATE,
                            *([t.delay_us, t.head_us, t.tail_us, t.delta_us, t.quality, t.reason]
                              if t else [""]*5+["文件异常"]), p.name])
