import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import Qt
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication

from upper_pc.data_store import SegmentStore, WaveSegment
from upper_pc.playback_page import PlaybackPage
from upper_pc.protocol import SegmentTelemetry


def _write_segment(folder, seg_idx, wave_id, voltage_mv=None, raw=1323):
    reading = None
    if voltage_mv is not None:
        reading = SegmentTelemetry(seg_idx, wave_id, voltage_mv, raw, int(voltage_mv > 0), 12)
    segment = WaveSegment(
        seg_idx, wave_id, packet_count=1, total_words=6, total_points=1, data_crc=0,
        x_values=[0], channels=[[wave_id], [2], [3], [4]], received_packets={0}, segment_tv=reading,
    )
    SegmentStore().save_csv(segment, folder)


class PlaybackTelemetryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.page = PlaybackPage()
        self.addCleanup(self.page.close)
        self.page.resize(1280, 820)
        self.page.show()

    def _import_folder(self, folder):
        with (
            patch("upper_pc.playback_page.QFileDialog.getExistingDirectory", return_value=str(folder)),
            patch("upper_pc.playback_page.QMessageBox.information"),
        ):
            self.page._open_folder()

    def test_imported_trend_gaps_and_point_click_open_matching_waveform(self):
        with tempfile.TemporaryDirectory() as directory:
            first, second = Path(directory) / "first", Path(directory) / "second"
            _write_segment(first, 9, 3, 24400)
            _write_segment(first, 9, 5, 24100)
            _write_segment(first, 10, 6, 24200)
            _write_segment(first, 11, 7, 0, 0)
            _write_segment(first, 12, 8)
            _write_segment(first, 13, 9, 23900, 0)
            _write_segment(first, 15, 10, 24000)
            _write_segment(second, 9, 2, 22000)
            for folder in (first, second, first):
                self._import_folder(folder)

            self.assertEqual(self.page.segment_table.rowCount(), 8)
            self.assertEqual(self.page._history_folder.count(), 2)
            self.page._chart_tabs.setCurrentIndex(1)
            QTest.qWait(50)

            pwr, temperature = self.page._history_curves
            self.assertEqual(pwr.xData.tolist(), [9, 10, 13, 15])
            self.assertEqual(pwr.yData.tolist(), [24.1, 24.2, 23.9, 24.0])
            self.assertEqual(pwr.opts["connect"].tolist(), [True, False, False, False])
            self.assertEqual(temperature.xData.tolist(), [9, 10, 15])
            self.assertEqual(temperature.opts["connect"].tolist(), [True, False, False])

            pwr_plot, temp_plot = self.page._history_plots
            self.assertEqual(pwr_plot.viewRange()[0], temp_plot.viewRange()[0])
            point = pwr.scatter.points()[0]
            pos = pwr_plot.mapFromScene(pwr.scatter.mapToScene(point.pos()))
            self.page.segment_table.selectAll()
            QTest.mouseClick(pwr_plot.viewport(), Qt.LeftButton, Qt.NoModifier, pos)
            self.assertEqual(self.page._chart_tabs.currentIndex(), 0)
            self.assertEqual([segment.key for segment in self.page.selected_segments()], [(9, 5)])
            self.page._refresh_plot()
            self.assertEqual(self.page._curves[0].yData.tolist(), [5])

            self.page._chart_tabs.setCurrentIndex(1)
            self.page._history_folder.setCurrentIndex(1)
            self.assertEqual(pwr.yData.tolist(), [22.0])
            self.page._clear_list()
            self.assertIsNone(pwr.xData)
            self.assertIsNone(temperature.xData)
