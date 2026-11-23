import tempfile
import unittest

from upper_pc.data_store import SegmentStore, merge_segments


class SegmentStoreTests(unittest.TestCase):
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
