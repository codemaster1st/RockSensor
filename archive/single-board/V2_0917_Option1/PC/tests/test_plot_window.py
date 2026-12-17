import unittest

from upper_pc.plot_window import PLOT_WINDOW_POINTS, select_plot_window


class PlotWindowTests(unittest.TestCase):
    def test_selects_first_fixed_window(self):
        x_values = list(range(1500))
        channels = [list(range(1500)) for _ in range(4)]

        window = select_plot_window(x_values, channels, page_index=0)

        self.assertEqual(window.axis_min, 1)
        self.assertEqual(window.axis_max, PLOT_WINDOW_POINTS)
        self.assertEqual(window.x_values[0], 1)
        self.assertEqual(window.x_values[-1], 1500)
        self.assertEqual(window.page_count, 1)

    def test_selects_later_fixed_window_without_full_axis_stretch(self):
        x_values = list(range(3000))
        channels = [list(range(3000)) for _ in range(4)]

        window = select_plot_window(x_values, channels)

        self.assertEqual(window.axis_min, 2000)
        self.assertEqual(window.axis_max, 4000)
        self.assertEqual(window.x_values[0], 2000)
        self.assertEqual(window.x_values[-1], 3000)
        self.assertEqual(window.page_index, 1)
        self.assertEqual(window.page_count, 2)


if __name__ == "__main__":
    unittest.main()
