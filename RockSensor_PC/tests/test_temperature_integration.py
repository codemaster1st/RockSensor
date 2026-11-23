import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from upper_pc.main_window import MainWindow, _temperature_config_path


PROBE_CONFIG = {
    "adc_full_scale_v": 3.0,
    "excitation_v": 1.3013,
    "pullup_ohms": 10000.0,
    "r0_ohms": 80154.2,
    "beta_k": 2943.78,
    "t0_c": 0.0,
    "min_c": -100.0,
    "max_c": 200.0,
}


class TemperaturePathTests(unittest.TestCase):
    def test_source_path_is_independent_of_current_directory(self):
        with patch.object(sys, "frozen", False, create=True):
            result = _temperature_config_path()
        self.assertEqual(result, Path(__file__).resolve().parents[1] / "temperature_config.json")

    def test_project_packaged_executable_uses_launchers_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            project = Path(tmp)
            (project / "upper_pc").mkdir()
            (project / "run_app.bat").write_text("@echo off", encoding="ascii")
            exe = project / "dist_temperature_20261029" / "RockSensor" / "RockSensor.exe"
            exe.parent.mkdir(parents=True)
            with patch.object(sys, "frozen", True, create=True), patch.object(sys, "executable", str(exe)):
                self.assertEqual(_temperature_config_path(), project / "temperature_config.json")

    def test_standalone_executable_uses_its_own_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "standalone" / "RockSensor.exe"
            exe.parent.mkdir()
            with patch.object(sys, "frozen", True, create=True), patch.object(sys, "executable", str(exe)):
                self.assertEqual(_temperature_config_path(), exe.parent / "temperature_config.json")


class TemperatureUiIntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from PySide6.QtWidgets import QApplication
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.path = Path(self.temp_dir.name) / "temperature_config.json"
        self.windows = []

    def tearDown(self):
        for window in self.windows:
            window.worker = None
            window.close()
            window.deleteLater()
        self.app.processEvents()
        self.temp_dir.cleanup()

    def make_window(self, config):
        self.path.write_text(json.dumps(config), encoding="utf-8")
        window = MainWindow(temperature_config_path=self.path)
        self.windows.append(window)
        window._on_connected("TEST (no port opened)")
        return window

    def test_real_probe_parameters_are_applied_to_display_only(self):
        window = self.make_window(PROBE_CONFIG)
        class FakeWorker:
            sent = []
            def send_bytes(self, data):
                self.sent.append(data)
        worker = FakeWorker()
        window.worker = worker
        before = [window.capture_page.log.toPlainText(), window.download_page.status_log.toPlainText()]
        window._on_text_received("TV V=21237 T=1342 F=03")
        self.assertIn("26.5", window.telemetry_label.text())
        self.assertEqual(window.telemetry.temperature_raw, 1342)
        self.assertNotIn("ADC", window.telemetry_label.text())
        self.assertIn("21.24 V", window.telemetry_label.text())
        self.assertEqual([window.capture_page.log.toPlainText(), window.download_page.status_log.toPlainText()], before)
        self.assertEqual(worker.sent, [])

    def test_invalid_temperature_config_does_not_hide_battery(self):
        config = dict(PROBE_CONFIG, beta_k=0)
        window = self.make_window(config)
        window._on_text_received("TV V=21237 T=1342 F=03")
        voltage, temperature, status = window.telemetry.display()
        self.assertEqual(voltage, "21.24 V")
        self.assertIn("配置", temperature)
        self.assertNotIn("26.5", temperature)
        self.assertTrue(window.telemetry.valid)

    def test_new_invalid_probe_reading_does_not_leave_old_normal_temperature(self):
        window = self.make_window(PROBE_CONFIG)
        window._on_text_received("TV V=21237 T=1342 F=03")
        self.assertIn("26.5", window.telemetry.display()[1])
        window._on_text_received("TV V=21237 T=0 F=03")
        voltage, temperature, status = window.telemetry.display()
        self.assertEqual(voltage, "21.24 V")
        self.assertNotIn("26.5", temperature)
        self.assertIn("--", temperature)
        self.assertNotIn("ADC", temperature)


if __name__ == "__main__":
    unittest.main()
