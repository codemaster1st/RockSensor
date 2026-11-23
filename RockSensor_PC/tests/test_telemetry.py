import os
from pathlib import Path
import tempfile
import unittest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from upper_pc.protocol import StreamParser, parse_temperature_voltage_line
from upper_pc.telemetry import TelemetryState
from test_protocol import _build_wave_frame


class TelemetryTests(unittest.TestCase):
    def test_strict_line_and_flag_meanings(self):
        reading = parse_temperature_voltage_line("TV V=21600 T=2048 F=03")
        self.assertEqual((reading.battery_mv, reading.temperature_raw), (21600, 2048))
        self.assertTrue(reading.valid)
        self.assertTrue(reading.updated)
        for line in (
            "TV V=21600 T=4096 F=03", "TV V=65536 T=0 F=03",
            "TV V=21600 T=2048 F=02", "TV V=21600 T=2048 F=FF",
            "TV V=-1 T=0 F=03", "TV V=21600 T=2048 F=3",
            "TV V=21600 T=2048 F=03 trailing",
        ):
            with self.subTest(line=line):
                self.assertIsNone(parse_temperature_voltage_line(line))

    def test_fragmented_telemetry_stat_and_binary_wave_remain_separate(self):
        frame = _build_wave_frame([[10, -20, 30, -40], [1, 2, 3, 4]])
        stream = b"TV V=21600 T=2048 F=03\r\nSTAT S=IDLE WAVES=1\r\n" + frame + b"TV V=21600 T=2048 F=01\r\n"
        for chunk_size in (1, 2, 7, 31, len(stream)):
            parser = StreamParser()
            events = []
            for pos in range(0, len(stream), chunk_size):
                events.extend(parser.feed(stream[pos:pos + chunk_size]))
            self.assertEqual([event.kind for event in events], ["text", "text", "wave", "text"])
            self.assertEqual(events[2].channels, [[10, 1], [-20, 2], [30, 3], [-40, 4]])
            self.assertTrue(parse_temperature_voltage_line(events[0].text).updated)
            self.assertFalse(parse_temperature_voltage_line(events[3].text).updated)

    def test_failure_and_disconnect_do_not_refresh_sample_time(self):
        now = [100.0]
        state = TelemetryState(lambda: now[0])
        state.set_connected(True)
        state.update(parse_temperature_voltage_line("TV V=21600 T=2048 F=03"))
        self.assertIn("21.60 V", state.display()[0])
        now[0] += 2
        state.update(parse_temperature_voltage_line("TV V=21600 T=2048 F=01"))
        self.assertEqual(state.last_success, 100.0)
        self.assertIn("未更新", state.display()[2])
        self.assertIn("2.0", state.display()[2])
        state.set_connected(False)
        self.assertIn("已断开", state.display()[2])
        state.set_connected(True)
        self.assertEqual(state.display()[0], "-- V")
        self.assertIsNone(state.last_success)

    def test_stale_no_data_and_unknown_cache_age(self):
        now = [0.0]
        state = TelemetryState(lambda: now[0])
        state.set_connected(True)
        state.update(parse_temperature_voltage_line("TV V=0 T=0 F=00"))
        self.assertIn("无有效数据", state.display()[2])
        self.assertEqual(state.display()[0], "-- V")
        state.update(parse_temperature_voltage_line("TV V=21600 T=2048 F=01"))
        self.assertIn("时间未知", state.display()[2])
        state.update(parse_temperature_voltage_line("TV V=21600 T=2048 F=03"))
        now[0] = 4
        self.assertIn("过时", state.display()[2])
        self.assertNotIn("ADC", state.display()[1])
        self.assertIn("输入超激励", state.display()[1])

    def test_temperature_error_does_not_hide_battery_or_update_freshness(self):
        state = TelemetryState(lambda: 10.0)
        state.set_connected(True)
        state.update(parse_temperature_voltage_line("TV V=21237 T=1741 F=03"))
        self.assertEqual(state.display()[0], "21.24 V")
        self.assertIn("高阻／疑似开路", state.display()[1])
        self.assertNotIn("ADC", state.display()[1])
        self.assertEqual(state.last_success, 10.0)
        state.update(parse_temperature_voltage_line("TV V=21237 T=0 F=03"))
        self.assertIn("疑似短路", state.display()[1])
        self.assertEqual(state.display()[0], "21.24 V")

    def test_configuration_error_only_suppresses_temperature(self):
        state = TelemetryState(temperature_config_error="bad file")
        state.set_connected(True)
        state.update(parse_temperature_voltage_line("TV V=21237 T=1367 F=03"))
        self.assertEqual(state.display()[0], "21.24 V")
        self.assertEqual(state.display()[1], "-- ℃（配置错误）")
        self.assertIn("有效", state.display()[2])

    def test_temperature_failure_cache_and_reconnection(self):
        now = [10.0]
        state = TelemetryState(lambda: now[0])
        state.set_connected(True)
        state.update(parse_temperature_voltage_line("TV V=21237 T=1367 F=03"))
        self.assertEqual(state.display()[1], "21.5 ℃")
        now[0] = 12.0
        state.update(parse_temperature_voltage_line("TV V=21237 T=1367 F=01"))
        self.assertEqual(state.display()[1], "21.5 ℃")
        self.assertEqual(state.last_success, 10.0)
        self.assertIn("未更新", state.display()[2])
        state.set_connected(False)
        self.assertEqual(state.display()[1], "21.5 ℃")
        self.assertIn("缓存值", state.display()[2])
        state.set_connected(True)
        self.assertEqual(state.display()[1], "-- ℃")


class FakeWorker:
    def __init__(self):
        self.sent = []

    def send_bytes(self, data):
        self.sent.append(data)


class TelemetryUiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from PySide6.QtWidgets import QApplication
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        from upper_pc.main_window import MainWindow
        self.config_directory = tempfile.TemporaryDirectory()
        self.window = MainWindow(
            temperature_config_path=Path(self.config_directory.name) / "missing.json"
        )
        self.fake_worker = FakeWorker()
        self.window.worker = self.fake_worker
        self.window._on_connected("TEST (no hardware opened)")

    def tearDown(self):
        self.window.worker = None
        self.window.close()
        self.window.deleteLater()
        self.app.processEvents()
        self.config_directory.cleanup()

    def test_capture_blocks_button_manual_ascii_and_hex_stat_until_stop_done(self):
        self.window.start_capture(100)
        self.assertEqual(self.fake_worker.sent, [b"CAPT00000064"])
        self.assertFalse(self.window.capture_page.stat_button.isEnabled())
        self.window.send_command("STAT")
        page = self.window.capture_page
        page.manual_input.setText("stat")
        page._send_manual()
        page.hex_radio.setChecked(True)
        page.manual_input.setText("53 54 41 54")
        page._send_manual()
        self.window.send_command("PLAY")
        self.assertEqual(self.fake_worker.sent, [b"CAPT00000064"])
        self.window.send_command("STOP")
        self.assertEqual(self.fake_worker.sent[-1], b"STOP")
        self.window._on_text_received("ACK STOP")
        self.assertFalse(page.stat_button.isEnabled())
        self.window._on_text_received("ACK STOP DONE")
        self.assertTrue(page.stat_button.isEnabled())
        self.window.send_command("STAT")
        self.assertEqual(self.fake_worker.sent[-1], b"STAT")

    def test_nand_health_button_uses_existing_command_and_capture_lock(self):
        page = self.window.capture_page
        page.nand_health_button.click()
        self.assertEqual(self.fake_worker.sent, [b"NAND"])
        reply = "NAND TOTAL=0x00000010 GOOD=0x0000000F BAD=0x00000001 HEALTH_BP=0x0000249F"
        self.window._on_text_received(reply)
        self.assertIn(reply, page.log.toPlainText())
        self.window.start_capture(100)
        self.assertFalse(page.nand_health_button.isEnabled())
        sent_before = list(self.fake_worker.sent)
        page.nand_health_button.click()
        self.window.send_command("NAND")
        self.assertEqual(self.fake_worker.sent, sent_before)
        self.window._on_text_received("ACK STOP")
        self.assertFalse(page.nand_health_button.isEnabled())
        self.window._on_text_received("ACK STOP DONE")
        page.nand_health_button.click()
        self.assertEqual(self.fake_worker.sent[-1], b"NAND")
        self.window._on_disconnected()
        self.assertFalse(page.nand_health_button.isEnabled())

    def test_terminal_error_unlocks_queries(self):
        self.window.start_capture(100)
        self.window._on_text_received("ERR SAVE")
        self.assertTrue(self.window.capture_page.stat_button.isEnabled())

    def test_long_capture_freshness_budget_resets_on_idle_and_next_caps(self):
        now = [100.0]
        self.window.telemetry.clock = lambda: now[0]
        self.window._on_text_received("TV V=21600 T=2048 F=03")
        self.window.start_capture(100000)
        self.assertEqual(self.window.telemetry.stale_after_s, 103.0)
        now[0] += 5.0
        self.assertNotIn("过时", self.window.telemetry.display()[2])
        self.window._on_text_received("ACK STOP DONE")
        self.assertEqual(self.window.telemetry.stale_after_s, 3.0)
        self.assertIn("过时", self.window.telemetry.display()[2])
        self.window.send_command("CAPS")
        self.assertEqual(self.window.telemetry.stale_after_s, 4.0)
        self.assertIn("过时", self.window.telemetry.display()[2])
        self.window._on_text_received("ERR SAVE")
        self.assertEqual(self.window.telemetry.stale_after_s, 3.0)
        self.window.start_capture(100000)
        self.window._on_text_received("STAT S=IDLE WAVES=1")
        self.assertEqual(self.window.telemetry.stale_after_s, 3.0)

    def test_telemetry_ui_labels_celsius_temperature_and_failure(self):
        self.window._on_text_received("TV V=21600 T=1367 F=03")
        self.assertIn("21.60 V", self.window.telemetry_label.text())
        self.assertIn("21.5 ℃", self.window.telemetry_label.text())
        success_time = self.window.telemetry.last_success
        self.window._on_text_received("TV V=21600 T=1367 F=01")
        self.assertIn("读取失败", self.window.telemetry_label.text())
        self.assertEqual(self.window.telemetry.last_success, success_time)
        self.window._on_disconnected()
        self.assertIn("已断开", self.window.telemetry_label.text())

    def test_repeated_valid_telemetry_only_updates_status_label(self):
        capture_log = self.window.capture_page.log
        download_log = self.window.download_page.status_log
        logs_before = [widget.toPlainText() for widget in (capture_log, download_log)]
        blocks_before = [widget.document().blockCount() for widget in (capture_log, download_log)]
        for sample in range(30):
            self.window._on_text_received(f"TV V={21600 + sample} T={1366 + sample} F=03")
            self.assertEqual(self.window.telemetry.temperature_raw, 1366 + sample)
            self.assertNotIn("ADC", self.window.telemetry_label.text())
            self.assertIn("℃", self.window.telemetry_label.text())
        self.assertIn("21.63 V", self.window.telemetry_label.text())
        success_time = self.window.telemetry.last_success
        self.window._on_text_received("TV V=21629 T=1395 F=01")
        self.assertIn("未更新", self.window.telemetry_label.text())
        self.assertEqual(self.window.telemetry.last_success, success_time)
        self.window._on_text_received("TV V=0 T=0 F=00")
        self.assertIn("无有效数据", self.window.telemetry_label.text())
        self.assertEqual([widget.toPlainText() for widget in (capture_log, download_log)], logs_before)
        self.assertEqual([widget.document().blockCount() for widget in (capture_log, download_log)], blocks_before)

    def test_command_errors_and_malformed_telemetry_still_log_and_unlock(self):
        self.window.start_capture(100)
        lines = ["ACK CAPT POINTS=0x000003E8 WAIT_MS=0x00000064", "ACK STOP"]
        for line in lines:
            self.window._on_text_received(line)
        self.assertFalse(self.window.capture_page.stat_button.isEnabled())
        self.window._on_text_received("ACK STOP DONE")
        self.assertTrue(self.window.capture_page.stat_button.isEnabled())
        self.window.start_capture(100)
        self.window._on_text_received("ERR SAVE")
        self.assertTrue(self.window.capture_page.stat_button.isEnabled())
        self.window._on_text_received("TV V=21600 T=invalid F=03")
        for widget in (self.window.capture_page.log, self.window.download_page.status_log):
            for text in lines + ["ACK STOP DONE", "ERR SAVE", "TV V=21600 T=invalid F=03"]:
                self.assertIn(text, widget.toPlainText())
        self.assertIn("温压报文格式无效", self.window.capture_page.log.toPlainText())


if __name__ == "__main__":
    unittest.main()
