import os
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
import csv
from binascii import crc_hqx
from pathlib import Path
import struct
import tempfile
import time
import unittest
import numpy as np
from PySide6.QtWidgets import QApplication
from upper_pc.dual_data import (DualSegment, _pack, HEADER, FIELDS, RATE, PairReceiver, parse_dual,
                                load_pair, timing, timing_stats)
from upper_pc.serial_worker import SerialWorker
from upper_pc.main_window import MainWindow
from upper_pc.protocol import StreamParser

ROOT = Path(__file__).resolve().parents[2]
APP = QApplication.instance() or QApplication([])


def sine(seq=0, delay=12.25, f=1000., run=0x1234FE78, drift=0):
    t = np.arange(1000)/RATE
    y = np.zeros((1000, 8), dtype=np.int32)
    lag = 1e-6 * (delay+drift*(np.arange(1000)-499.5)/500)
    for i in range(4):
        y[:, i] = 35200+2e6*np.sin(2*np.pi*f*t+1.2+i)
        y[:, 4+i] = -183200+4e6*np.sin(2*np.pi*f*(t-lag)+1.2+i)
    buf = np.frombuffer(_pack(y), np.uint8).reshape(-1, 24)
    meta = dict(run=run, seq=seq, seg3=400+seq, wave3=401+seq, seg2=60+seq, wave2=61+seq,
                first3=266260, first2=266245, span3=2045951, span2=2045954,
                wait_ms=100, crc3=crc_hqx(buf[:, :12].tobytes(),65535),
                crc2=crc_hqx(buf[:, 12:].tobytes(),65535),
                tv_valid=1, pwr_mv=15160, temp_raw=1710, points=1000)
    return DualSegment(meta, y)


def frames(seg):
    raw = _pack(seg.samples)
    out = []
    for i in range(63):
        d = dict(seg.meta, packet=i, packets=63, start=16*i, samples=16 if i<62 else 8)
        payload = HEADER.pack(*(d[k] for k in FIELDS)) + raw[i*384:i*384+384]
        body = b"\xa5\x5a\x01\x04" + struct.pack(">HH", i+1, len(payload)) + payload
        out.append(body+struct.pack(">H", crc_hqx(body, 65535)))
    return out


class Serial:
    is_open = True
    in_waiting = 0
    def __init__(self):
        self.writes = []
    def write(self, data):
        self.writes.append(data)
        return len(data)
    def flush(self):
        pass


def worker():
    w = SerialWorker("test")
    w._serial = Serial()
    w.send_bytes(b"DLST")
    return w


class DualTests(unittest.TestCase):
    def test_firmware_frames(self):
        f = ROOT / "checks/paired_fixture.bin"
        self.assertTrue(f.exists(), "build_sim.py must generate paired_fixture.bin")
        w = worker()
        pairs, errors = [], []
        w.dual_received.connect(pairs.append)
        w.error.connect(errors.append)
        buf = f.read_bytes()
        for i in range(0, len(buf), 41):
            w._process_received(buf[i:i+41])
        self.assertEqual(errors, [])
        self.assertEqual(w._download.state, "completed")
        self.assertEqual(len(pairs), 2)
        for k, seg in enumerate(pairs):
            m = seg.meta
            self.assertEqual((m['seg3'],m['seg2'],m['seq']), (k+2,k,k))
            self.assertEqual((m['pwr_mv'],m['temp_raw'],m['span2']), (15430,1800,999*2048))
            for col, b in [(0,3),(4,2)]:
                expected = ((np.arange(6000)*1031+b*19775+k) % 65536).astype(">u2").tobytes()
                self.assertEqual(np.frombuffer(_pack(seg.samples),np.uint8).reshape(-1,24)[:,3*col:3*col+12].tobytes(),expected)

    def test_phase_signed(self):
        for freq in (1000, 3000, 5000):
            for us in (-22.76, 0, 0.76, 27.2):
                t = timing(sine(delay=us, f=freq), 3, 3, freq)
                self.assertAlmostEqual(t.delay_us, us, places=3)
                self.assertAlmostEqual(t.delta_us, 0, places=3)
                self.assertGreater(t.quality, 0.9999)

    def test_ambiguity_and_wrap(self):
        self.assertAlmostEqual(timing(sine(delay=210, f=5000), 1, 1, 5000).delay_us, 10, places=3)
        mean, std, pp = timing_stats([99.95,-99.95], 5000)
        self.assertAlmostEqual(abs(mean), 100.)
        self.assertAlmostEqual(std, .05)
        self.assertAlmostEqual(pp, .10)

    def test_drift_and_invalid(self):
        s = sine(drift=1.2)
        self.assertAlmostEqual(timing(s,0,0,1000).delta_us,1.2,delta=0.06)
        self.assertIsNone(timing(s,0,0,150).delay_us)
        self.assertIsNone(timing(s,0,0,4000).delay_us)
        s.samples[3,0] = -8388608
        self.assertIsNone(timing(s,0,0,1000).delay_us)
        s.samples[:,0] = 0
        self.assertIsNone(timing(s,0,0,1000).delay_us)
        with self.assertRaises(ValueError):
            timing(s,0,0,30000)

    def test_csv(self):
        with tempfile.TemporaryDirectory() as td:
            s = sine()
            p = s.save(Path(td))
            self.assertEqual(s.save(Path(td)), p)
            z = load_pair(p)
            self.assertEqual(z.meta, s.meta)
            np.testing.assert_array_equal(s.samples, z.samples)
            with self.assertRaises(ValueError):
                sine(delay=34).save(Path(td))
            data = p.read_text(encoding="utf-8-sig")
            p.write_text(data.replace(",15160,", ",15161,"), encoding="utf-8-sig")
            with self.assertRaisesRegex(ValueError, "CRC"):
                load_pair(p)
            p.write_text(data.replace(str(s.samples[0, 0]), "5",1), encoding="utf-8-sig")
            with self.assertRaisesRegex(ValueError,"CRC"):
                load_pair(p)

    def test_pair_reject(self):
        f = frames(sine())
        for data in (f[:12]+f[13:],f[:-1],f[:9]+[f[8]]+f[9:],f[:30]+frames(sine(4))[30:]):
            w = worker()
            good, failures = [], []
            w.dual_received.connect(good.append)
            w.error.connect(failures.append)
            for x in data:
                w._process_received(x)
            w._process_received(b"DUAL SENT=00000001 SKIPPED=00000000\r\nACK PLAY DONE\r\n")
            self.assertEqual(w._download.state, "failed")
            self.assertFalse(good)
            self.assertTrue(failures)

    def test_crc_paths(self):
        s = sine()
        f = frames(s)
        bad = bytearray(f[12])
        bad[100] ^= 1
        self.assertTrue(any(e.kind=="error" for e in StreamParser().feed(bad)))
        s.meta["crc2"] ^= 1
        recv = PairReceiver()
        with self.assertRaisesRegex(ValueError,"V2"):
            for x in frames(s):
                recv.push(*parse_dual(x[8:-2]))

    def test_stop_boundary(self):
        for stale in (False, True):
            w = worker()
            w.send_bytes(b"PSTP")
            f = frames(sine())
            for item in f[:-1]:
                w._process_received(item)
            self.assertEqual(w._serial.writes,[b"DLST"])
            w._process_received(f[-1], 0 if stale else time.monotonic())
            if stale:
                self.assertEqual(w._serial.writes,[b"DLST"])
                continue
            self.assertEqual(w._serial.writes,[b"DLST",b"PSTP"])
            w._process_received(b"ACK PSTP\r\n")
            self.assertEqual(w._download.state,"stopped")

    def test_two_boards_one_serial(self):
        win = MainWindow()
        page = win.dual_page
        w = SerialWorker("test")
        w._serial = Serial()
        win.worker = w
        win._on_connected("offline simulator")
        page.probe.click()
        self.assertEqual(w._serial.writes, [b"STAT"])
        page.start.click()
        self.assertEqual(w._serial.writes[-1], b"CAPT00000064")
        self.assertFalse(page.latest.isEnabled())
        page.stop.click()
        self.assertEqual(w._serial.writes[-1], b"STOP")
        win._on_text_received("ACK STOP DONE")
        win._on_text_received("DUAL LINK=00000000 V2_STATE=00000000 RUN=1234ABCD SAVED=00000014 ERR=00000000")
        win._on_text_received("SYNC RUN2=1234ABCD SAVED2=00000014 E3=000003E9 E2=000003E9")
        self.assertIn("1001 / 1001",page.state.text())
        self.assertIn("20 段",page.state.text())
        win._on_text_received("SYNC RUN2=1234ABCD SAVED2=00000016 E3=000003E9 E2=000003E9")
        self.assertIn("不一致",page.state.text())
        page.latest.click()
        self.assertEqual(w._serial.writes[-1], b"DLST")
        self.assertFalse(page.start.isEnabled())
        win.worker = None
        win.close()
        win.deleteLater()

    def test_qt(self):
        with tempfile.TemporaryDirectory() as td:
            win = MainWindow()
            win.centralWidget().setCurrentIndex(1)
            win.show()
            page = win.dual_page
            page.folder = Path(td)
            page.add_segment(sine())
            page.add_segment(sine(1,12.6))
            APP.processEvents()
            self.assertEqual(page.table.rowCount(),2)
            self.assertEqual(len(page.primary.listDataItems()),2)
            self.assertIn("2 / 2",page.stats.text())
            page.mode.setCurrentIndex(1)
            self.assertTrue(all(len(w.listDataItems())==2 for w in page.four))
            page.freq.setValue(3000)
            self.assertIn("0 / 2",page.stats.text())
            page.freq.setValue(1000)
            page.add_segment(sine(run=28))
            page.run.setCurrentIndex(0)
            path = Path(td)/"test.csv"
            page.export_to(path)
            with path.open(encoding="utf-8-sig",newline="") as f:
                rows=list(csv.reader(f))
            self.assertEqual(len(rows),3)
            self.assertAlmostEqual(float(rows[1][8]),12.25,places=3)
            self.assertEqual(page.table.rowCount(),2)
            win.close()
            win.deleteLater()
