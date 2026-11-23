import copy
import functools
import os
import struct
import threading
from time import monotonic
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from upper_pc.download_control import DownloadControl
from upper_pc.protocol import MAGIC, crc16_ccitt
from upper_pc.serial_worker import SerialWorker


@functools.lru_cache(maxsize=12)
def segment_packets(seg=0, points=1000):
    values = [[(i * 37) % 6000 - 3000, -i, i * 3, 123456 - i * 2] for i in range(points)]
    raw = b"".join((v & 0xFFFFFF).to_bytes(3, "big") for row in values for v in row)
    data_crc = crc16_ccitt(raw)
    count = (points + 15) // 16
    packets = []
    for packet, start in enumerate(range(0, points, 16)):
        rows = values[start:start + 16]
        channels = [list(channel) for channel in zip(*rows)]
        meta = dict(seg_idx=seg, wave_id=seg+1, packet_index=packet,
                    packet_count=count, total_words=points*6, total_points=points,
                    sample_index=start, sample_count=len(rows), channel_count=4,
                    sample_bytes=3, data_crc=data_crc)
        payload = struct.pack(">IIIIIIIHBBHH", seg, seg+1, packet, count,
                              points*6, points, start, len(rows), 4, 3, data_crc, 0)
        payload += raw[start*12:(start+len(rows))*12]
        frame = MAGIC + bytes([1, 3]) + struct.pack(">HH", 0xC000+packet, len(payload)) + payload
        frame += struct.pack(">H", crc16_ccitt(frame))
        packets.append((meta, channels, frame))
    return packets


class FakeSerial:
    def __init__(self, incoming=b"", acknowledge=False):
        self.incoming = bytearray(incoming)
        self.is_open = True
        self.writes = []
        self.write_threads = []
        self.read_sizes = []
        self.acknowledge = acknowledge
        self.worker = None
        self.last_input_delivered_at = None
        self.pstp_after_input_s = None

    @property
    def in_waiting(self):
        return len(self.incoming)

    def write(self, data):
        self.writes.append(data)
        self.write_threads.append(threading.get_ident())
        if data == b"PSTP" and self.acknowledge:
            if self.last_input_delivered_at is not None:
                self.pstp_after_input_s = monotonic() - self.last_input_delivered_at
            self.incoming.extend(b"ACK PSTP\r\nTV V=21350 T=1780 F=03\r\n")
        return len(data)

    def flush(self):
        pass

    def read(self, size):
        self.read_sizes.append(size)
        result = bytes(self.incoming[:size])
        del self.incoming[:size]
        if result and not self.incoming:
            self.last_input_delivered_at = monotonic()
        if not result and self.worker is not None:
            self.worker._running = False
        return result

    def cancel_read(self):
        pass

    def close(self):
        self.is_open = False


class DownloadControlTests(unittest.TestCase):
    def setUp(self):
        self.now = [10.0]
        self.control = DownloadControl(clock=lambda: self.now[0])
        self.control.start()

    def test_pending_stop_waits_for_all_63_packets_and_segment_crc(self):
        self.assertTrue(self.control.request_stop())
        self.assertFalse(self.control.request_stop())
        packets = segment_packets()
        self.assertEqual(len(packets), 63)
        for meta, channels, _ in packets[:-1]:
            self.assertFalse(self.control.observe_wave(meta, channels))
        self.assertTrue(self.control.observe_wave(*packets[-1][:2]))
        self.assertTrue(self.control.take_stop_at_boundary())
        self.assertFalse(self.control.take_stop_at_boundary())
        self.assertEqual(self.control.state, "waiting_ack")

    def test_late_click_does_not_send_in_previous_window(self):
        for meta, channels, _ in segment_packets():
            self.control.observe_wave(meta, channels)
        self.assertFalse(self.control.take_stop_at_boundary())
        self.control.request_stop()
        for meta, channels, _ in segment_packets(1):
            complete = self.control.observe_wave(meta, channels)
        self.assertTrue(complete)
        self.assertTrue(self.control.take_stop_at_boundary())

    def test_missing_duplicate_reordered_or_changed_metadata_rejects_boundary(self):
        packets = segment_packets(points=32)
        cases = [packets[1:], [packets[0], packets[0], packets[1]], list(reversed(packets))]
        changed = copy.deepcopy(packets)
        changed[-1][0]["total_points"] = 33
        cases.append(changed)
        for case in cases:
            self.control.start()
            self.control.request_stop()
            complete = False
            for meta, channels, _ in case:
                complete = self.control.observe_wave(meta, channels)
            self.assertFalse(complete)
            self.assertEqual(self.control.state, "stop_pending")

    def test_bad_whole_segment_crc_does_not_trigger_stop(self):
        for meta, channels, _ in segment_packets(points=32):
            changed = dict(meta, data_crc=meta["data_crc"] ^ 1)
            complete = self.control.observe_wave(changed, channels)
        self.assertFalse(complete)

    def test_corrupt_packet_invalidates_segment_but_next_segment_recovers(self):
        packets = segment_packets(points=32)
        self.control.observe_wave(*packets[0][:2])
        self.control.invalidate_segment()
        self.assertFalse(self.control.observe_wave(*packets[1][:2]))
        for meta, channels, _ in segment_packets(1, 32):
            complete = self.control.observe_wave(meta, channels)
        self.assertTrue(complete)

    def test_ack_timeout_does_not_claim_stop_or_resend(self):
        self.control.request_stop()
        self.control.take_stop_at_boundary()
        self.now[0] += 0.8
        timeout_message = self.control.poll()
        self.assertIn("尚未确认", timeout_message)
        self.assertIn("关闭并重新打开串口后查询状态", timeout_message)
        self.assertTrue(self.control.active)
        self.assertEqual(self.control.state, "stop_unconfirmed")
        self.assertIsNone(self.control.poll())
        self.assertFalse(self.control.take_stop_at_boundary())
        self.control.observe_text("ACK PSTP")
        self.assertFalse(self.control.active)
        self.assertEqual(self.control.state, "stopped")

    def test_pending_timeout_and_terminal_paths_clear_request(self):
        self.control.request_stop()
        self.now[0] += 6
        self.assertIn("尚未发送", self.control.poll())
        for reply, state in [("ACK PLAY DONE", "completed"), ("ACK PSTP", "stopped"), ("ERR PLAY", "failed")]:
            self.control.start()
            self.control.request_stop()
            if reply == "ACK PSTP":
                self.control.take_stop_at_boundary()
            self.control.observe_text(reply)
            self.assertFalse(self.control.active)
            self.assertEqual(self.control.state, state)
            self.control.start()
            self.assertFalse(self.control.take_stop_at_boundary())

    def test_unrequested_or_unsent_stop_ack_and_capture_ack_cannot_stop_download(self):
        self.control.observe_text("ACK PSTP")
        self.assertTrue(self.control.active)
        self.assertEqual(self.control.state, "downloading")
        self.control.request_stop()
        self.control.observe_text("ACK PSTP")
        self.assertEqual(self.control.state, "stop_pending")
        self.control.take_stop_at_boundary()
        self.control.observe_text("ACK STOP DONE")
        self.assertEqual(self.control.state, "waiting_ack")
        self.control.observe_text("ACK PSTP")
        self.assertEqual(self.control.state, "stopped")
        self.control.start()
        self.assertFalse(self.control.stop_sent)
        self.control.observe_text("ACK PSTP")
        self.assertTrue(self.control.active)


class SerialStopTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from PySide6.QtWidgets import QApplication
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.worker = SerialWorker("FAKE-NO-HARDWARE")
        self.serial = FakeSerial()
        self.worker._serial = self.serial
        self.worker.send_bytes(b"PLAY")

    def tearDown(self):
        self.worker._serial = None
        self.worker.deleteLater()
        self.app.processEvents()

    def feed_segment(self, seg=0, tail_suffix=b"", chunk_size=512):
        data = b"".join(p[2] for p in segment_packets(seg)) + tail_suffix
        if chunk_size is None:
            self.worker._process_received(data)
        else:
            for start in range(0, len(data), chunk_size):
                self.worker._process_received(data[start:start+chunk_size])

    def test_all_stop_entries_defer_and_send_before_gui_tail(self):
        observed = []
        self.worker.wave_received.connect(lambda meta, _: observed.append((meta["packet_index"], list(self.serial.writes))))
        self.worker.send_bytes(b"STOP")
        self.worker.send_bytes(b"PSTP")
        self.assertEqual(self.serial.writes, [b"PLAY"])
        self.feed_segment(chunk_size=7)
        self.assertEqual(self.serial.writes, [b"PLAY", b"PSTP"])
        self.assertEqual(observed[-1][1][-1], b"PSTP")

    def test_segment_telemetry_binds_only_once_before_its_first_packet(self):
        observed = []
        self.worker.wave_received.connect(lambda meta, _: observed.append(meta))
        first_line = b"SEGTV S=00000012 W=00000013 V=52EE T=052B F=0001 MS=00003039 C=7C80\r\n"
        failed_line = b"SEGTV S=00000013 W=00000014 V=0000 T=0000 F=0000 MS=0000311B C=8FCA\r\n"
        packets = segment_packets(18, 32)
        self.worker._process_received(first_line[:23])
        self.worker._process_received(first_line[23:-1])
        self.worker._process_received(first_line[-1:] + packets[0][2])
        self.assertEqual(observed[0]["segment_tv"].attempt_ms, 12345)
        self.assertTrue(observed[0]["segment_tv"].valid)

        self.worker.send_bytes(b"PSTP")
        self.worker._process_received(packets[1][2] + failed_line)
        self.assertNotIn("segment_tv", observed[1])
        self.assertEqual(self.serial.writes, [b"PLAY"])

        second = segment_packets(19, 32)
        self.worker._process_received(second[0][2])
        self.assertFalse(observed[2]["segment_tv"].valid)
        self.assertEqual(observed[2]["segment_tv"].attempt_ms, 12571)
        self.assertEqual(self.serial.writes, [b"PLAY"])
        self.worker._process_received(second[1][2])
        self.assertEqual(self.serial.writes, [b"PLAY", b"PSTP"])

    def test_unpaired_segment_telemetry_does_not_follow_other_waves_or_downloads(self):
        observed = []
        self.worker.wave_received.connect(lambda meta, _: observed.append(meta))
        reading = b"SEGTV S=00000012 W=00000013 V=52EE T=052B F=0001 MS=00003039 C=7C80\r\n"
        packet = segment_packets(18, 1)[0][2]
        self.worker._process_received(reading + segment_packets(19, 1)[0][2] + packet)
        self.worker._process_received(reading + b"ACK PLAY DONE\r\n")
        self.worker._process_received(reading)  # Idle between downloads.
        self.worker.send_bytes(b"PLAY")
        self.worker._process_received(packet)
        self.assertEqual(len(observed), 3)
        self.assertTrue(all("segment_tv" not in meta for meta in observed))

    def test_bad_optional_telemetry_crc_does_not_block_stop(self):
        observed = []
        self.worker.wave_received.connect(lambda meta, _: observed.append(meta))
        bad_line = b"SEGTV S=00000012 W=00000013 V=52EE T=052B F=0001 MS=00003039 C=0000\r\n"
        self.worker.send_bytes(b"PSTP")
        self.worker._process_received(bad_line + segment_packets(18, 1)[0][2])
        self.assertNotIn("segment_tv", observed[0])
        self.assertEqual(self.serial.writes, [b"PLAY", b"PSTP"])

    def test_coalesced_next_frame_or_partial_frame_defers_to_next_boundary(self):
        next_packets = segment_packets(1)
        for prefix_length in (1, 7, len(next_packets[0][2])):
            with self.subTest(prefix_length=prefix_length):
                self.worker._parser.reset()
                self.worker._download.start()
                self.worker._download.request_stop()
                self.serial.writes.clear()
                prefix = next_packets[0][2][:prefix_length]
                for _, _, frame in segment_packets()[:-1]:
                    self.worker._process_received(frame)
                self.worker._process_received(segment_packets()[-1][2] + prefix)
                self.assertEqual(self.serial.writes, [])
                remaining = next_packets[0][2][prefix_length:] + b"".join(p[2] for p in next_packets[1:])
                for start in range(0, len(remaining), 512):
                    self.worker._process_received(remaining[start:start+512])
                self.assertEqual(self.serial.writes, [b"PSTP"])

    def test_slow_local_batch_or_bytes_already_waiting_do_not_send(self):
        self.worker.send_bytes(b"PSTP")
        self.worker._process_received(b"".join(p[2] for p in segment_packets()), received_at=0)
        self.assertEqual(self.serial.writes, [b"PLAY"])
        self.serial.incoming.extend(b"next data")
        self.feed_segment(1)
        self.assertEqual(self.serial.writes, [b"PLAY"])

    def test_crc_failure_and_natural_done_do_not_send_pstp(self):
        self.worker.send_bytes(b"PSTP")
        packets = segment_packets()
        corrupt = bytearray(packets[15][2])
        corrupt[-1] ^= 1
        data = b"".join(bytes(corrupt) if i == 15 else p[2] for i, p in enumerate(packets))
        self.worker._process_received(data + b"ACK PLAY DONE\r\n")
        self.assertEqual(self.serial.writes, [b"PLAY"])
        self.assertEqual(self.worker._download.state, "completed")

    def test_ordinary_download_commands_are_blocked_and_terminal_tv_still_arrives(self):
        errors, texts = [], []
        self.worker.error.connect(errors.append)
        self.worker.text_received.connect(texts.append)
        for command in (b"STAT", b"NAND", b"CLER", b"CAPS", b"PLAY"):
            self.worker.send_bytes(command)
        self.assertEqual(self.serial.writes, [b"PLAY"])
        self.assertEqual(len(errors), 5)
        self.worker.send_bytes(b"PSTP")
        self.feed_segment()
        self.worker._process_received(b"ACK PSTP\r\nTV V=21350 T=1780 F=03\r\n")
        self.assertFalse(self.worker._download.active)
        self.assertEqual(texts[-1], "TV V=21350 T=1780 F=03")
        self.worker.send_bytes(b"STAT")
        self.assertEqual(self.serial.writes[-1], b"STAT")

    def test_fake_serial_thread_reads_available_tail_and_sends_in_worker_thread(self):
        stream = b"".join(p[2] for p in segment_packets())
        fake = FakeSerial(stream, acknowledge=True)
        fake.worker = self.worker
        self.worker._serial = fake
        self.worker._download.request_stop()
        states, texts = [], []
        self.worker.download_state_changed.connect(states.append)
        self.worker.text_received.connect(texts.append)
        with patch("serial.Serial", return_value=fake) as opened:
            self.worker.start()
            self.assertTrue(self.worker.wait(2000))
        self.app.processEvents()
        self.assertEqual(opened.call_args.kwargs["timeout"], 0.01)
        self.assertEqual(fake.read_sizes[0], 1)
        self.assertEqual(fake.writes, [b"PSTP"])
        self.assertIsNotNone(fake.pstp_after_input_s)
        self.assertLess(fake.pstp_after_input_s, 0.020)
        self.assertNotEqual(fake.write_threads[0], threading.get_ident())
        self.assertIn("stopped", states)
        self.assertIn("disconnected", states)
        self.assertIn("TV V=21350 T=1780 F=03", texts)
        self.assertFalse(self.worker._download.active)

    def test_receive_status_failure_reports_error_and_disconnects_cleanly(self):
        import serial
        class StatusFailureSerial(FakeSerial):
            @property
            def in_waiting(self):
                return 0
        fake = StatusFailureSerial(b"x")
        fake.worker = self.worker
        self.worker._serial = fake
        errors, states = [], []
        self.worker.error.connect(errors.append)
        self.worker.download_state_changed.connect(states.append)
        with patch("serial.Serial", return_value=fake), patch.object(
                self.worker, "_process_received", side_effect=serial.SerialException("status gone")):
            self.worker.run()
        self.assertTrue(any("status gone" in error for error in errors))
        self.assertIn("disconnected", states)
        self.assertFalse(fake.is_open)
        self.assertFalse(self.worker._download.active)


class DownloadUiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from PySide6.QtWidgets import QApplication
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        from upper_pc.main_window import MainWindow
        self.window = MainWindow()
        self.worker = SerialWorker("FAKE-NO-HARDWARE")
        self.serial = FakeSerial()
        self.worker._serial = self.serial
        self.window.worker = self.worker
        self.worker.download_state_changed.connect(self.window._on_download_state)
        self.worker.text_received.connect(self.window._on_text_received)
        self.window._on_connected("TEST (no hardware)")

    def tearDown(self):
        self.window.worker = None
        self.worker._serial = None
        self.window.close()
        self.window.deleteLater()
        self.worker.deleteLater()
        self.app.processEvents()

    def test_ui_pending_ack_and_telemetry_recovery_without_text_spam(self):
        self.window.send_command("PLAY")
        self.assertFalse(self.window.capture_page.nand_health_button.isEnabled())
        self.window.download_page.stop_button.click()
        self.assertIn("等待当前段", self.window.download_page.download_status_label.text())
        self.assertGreaterEqual(self.window.telemetry_label.minimumWidth(), 460)
        self.assertEqual(self.serial.writes, [b"PLAY"])
        self.assertFalse(self.window.download_page.stop_button.isEnabled())
        for _, _, frame in segment_packets():
            self.worker._process_received(frame)
        self.assertIn("等待设备确认", self.window.download_page.download_status_label.text())
        self.assertTrue(self.window._download_active)
        self.worker._process_received(b"ACK PSTP\r\n")
        self.assertIn("已确认停止", self.window.download_page.download_status_label.text())
        self.assertFalse(self.window._download_active)
        self.assertTrue(self.window.capture_page.nand_health_button.isEnabled())
        before = self.window.download_page.status_log.toPlainText()
        self.worker._process_received(b"TV V=21350 T=1780 F=03\r\n")
        self.assertIn("21.35 V", self.window.telemetry_label.text())
        self.assertEqual(before, self.window.download_page.status_log.toPlainText())

    def test_threaded_download_shows_segment_values_without_changing_live_telemetry(self):
        self.worker.wave_received.connect(self.window._on_wave_received)
        self.window._on_text_received("TV V=21350 T=1342 F=03")
        live_before = self.window.telemetry_label.text()
        self.window.send_command("PLAY")
        recorded = b"SEGTV S=00000012 W=00000013 V=52EE T=052B F=0001 MS=00003039 C=7C80\r\n"
        failed = b"SEGTV S=00000013 W=00000014 V=0000 T=0000 F=0000 MS=0000311B C=8FCA\r\n"
        stream = (
            recorded + segment_packets(18, 1)[0][2]
            + failed + segment_packets(19, 1)[0][2]
            + segment_packets(20, 1)[0][2] + b"ACK PLAY DONE\r\n"
        )
        fake = FakeSerial(stream)
        fake.worker = self.worker
        with patch("serial.Serial", return_value=fake):
            self.worker.start()
            self.assertTrue(self.worker.wait(2000))
        self.app.processEvents()

        table = self.window.download_page.segment_table
        self.assertEqual(table.rowCount(), 3)
        self.assertEqual(table.item(0, 7).text(), "21.23 V")
        self.assertRegex(table.item(0, 8).text(), r"^-?\d+\.\d ℃$")
        self.assertEqual(table.item(1, 7).text(), "读取失败")
        self.assertEqual(table.item(1, 8).text(), "读取失败")
        self.assertEqual(table.item(2, 7).text(), "无记录")
        self.assertEqual(table.item(2, 8).text(), "无记录")
        self.assertEqual(self.window.telemetry_label.text(), live_before)

    def test_manual_ascii_hex_and_stop_command_share_deferred_path(self):
        self.window.send_command("PLAY")
        for command in (b"STAT", b"NAND", b"CAPS"):
            self.window.send_bytes(command)
        self.assertEqual(self.serial.writes, [b"PLAY"])
        page = self.window.capture_page
        page.hex_radio.setChecked(True)
        page.manual_input.setText("50 53 54 50")
        page._send_manual()
        self.assertEqual(self.serial.writes, [b"PLAY"])
        self.assertEqual(self.worker._download.state, "stop_pending")
        self.window.send_command("STOP")
        self.assertEqual(self.serial.writes, [b"PLAY"])

    def test_normal_completion_failure_and_disconnect_release_download_controls(self):
        for terminal in ("ACK PLAY DONE", "ERR PLAY"):
            self.window.send_command("PLAY")
            self.worker._process_received((terminal+"\r\n").encode())
            self.assertFalse(self.window._download_active)
            self.assertTrue(self.window.capture_page.stat_button.isEnabled())
        self.window.send_command("PLAY")
        self.window._on_disconnected()
        self.assertFalse(self.window._download_active)
        self.assertFalse(self.window.download_page.stop_button.isEnabled())

    def test_text_display_path_cannot_bypass_worker_stop_confirmation(self):
        self.window.send_command("PLAY")
        self.window._on_text_received("ACK PSTP")
        self.window._on_text_received("ACK STOP DONE")
        self.assertTrue(self.window._download_active)
        self.worker._process_received(b"ACK PSTP\r\nACK STOP DONE\r\n")
        self.assertTrue(self.window._download_active)
        self.assertEqual(self.worker._download.state, "downloading")


if __name__ == "__main__":
    unittest.main()
