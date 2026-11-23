import tempfile
import unittest

from upper_pc.data_store import SegmentStore, load_csv_file, merge_segments
from upper_pc.protocol import SegmentTelemetry


class SegmentStoreTests(unittest.TestCase):
    def test_segment_telemetry_csv_round_trip_and_optional_corruption(self):
        store = SegmentStore()
        channels = [[1], [2], [3], [4]]
        readings = (
            SegmentTelemetry(1, 2, 21230, 1323, 1, 12345),
            SegmentTelemetry(1, 2, 0, 0, 0, 12571),
            None,
        )
        with tempfile.TemporaryDirectory() as folder:
            for reading in readings:
                with self.subTest(reading=reading):
                    segment = store.append_packet(
                        dict(seg_idx=1, wave_id=2, packet_count=1, sample_count=1,
                             total_points=1, segment_tv=reading),
                        channels,
                    )
                    path = store.save_csv(segment, folder)
                    content = path.read_text(encoding="utf-8-sig")
                    loaded = load_csv_file(path)
                    self.assertEqual(loaded.key, (1, 2))
                    self.assertEqual(loaded.segment_tv, reading)
                    self.assertEqual(loaded.channels, channels)
                    self.assertIn("sample_index,CH1,CH2,CH3,CH4\n0,1,2,3,4\n", content)
                    if reading is None:
                        self.assertNotIn("seg_tv_", content)
                    else:
                        corrupt = content.replace(f"seg_tv_attempt_ms,{reading.attempt_ms}",
                                                  "seg_tv_attempt_ms,42")
                        path.write_text(corrupt, encoding="utf-8-sig")
                        loaded = load_csv_file(path)
                        self.assertIsNone(loaded.segment_tv)
                        self.assertEqual(loaded.channels, channels)

    def test_append_packets_and_complete_segment(self):
        store = SegmentStore()
        meta0 = {
            "seg_idx": 1,
            "wave_id": 2,
            "packet_index": 0,
            "packet_count": 2,
            "total_words": 48,
            "total_points": 4,
            "sample_index": 0,
            "sample_count": 2,
            "data_crc": 0x1234,
        }
        meta1 = dict(meta0, packet_index=1, sample_index=2)

        segment = store.append_packet(meta0, [[1, 2], [3, 4], [5, 6], [7, 8]])
        self.assertFalse(segment.complete)
        segment = store.append_packet(meta1, [[9, 10], [11, 12], [13, 14], [15, 16]])

        self.assertTrue(segment.complete)
        self.assertEqual(segment.progress_text, "2/2")
        self.assertEqual(segment.x_values, [0, 1, 2, 3])
        self.assertEqual(segment.channels[0], [1, 2, 9, 10])

    def test_merge_segments_and_save_csv(self):
        store = SegmentStore()
        first = store.append_packet(
            {
                "seg_idx": 1,
                "wave_id": 1,
                "packet_index": 0,
                "packet_count": 1,
                "total_words": 24,
                "total_points": 2,
                "sample_index": 0,
                "sample_count": 2,
                "data_crc": 0xAAAA,
            },
            [[1, 2], [3, 4], [5, 6], [7, 8]],
        )
        second = store.append_packet(
            {
                "seg_idx": 2,
                "wave_id": 2,
                "packet_index": 0,
                "packet_count": 1,
                "total_words": 12,
                "total_points": 1,
                "sample_index": 0,
                "sample_count": 1,
                "data_crc": 0xBBBB,
            },
            [[9], [10], [11], [12]],
        )

        x_values, channels = merge_segments([first, second])
        self.assertEqual(x_values, [0, 1, 2])
        self.assertEqual(channels[0], [1, 2, 9])

        with tempfile.TemporaryDirectory() as tmpdir:
            path = store.save_csv(first, tmpdir)
            content = path.read_text(encoding="utf-8-sig")
            self.assertIn("sample_index,CH1,CH2,CH3,CH4", content)
            self.assertIn("0,1,3,5,7", content)


if __name__ == "__main__":
    unittest.main()
