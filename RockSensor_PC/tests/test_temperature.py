import json
import math
from pathlib import Path
import tempfile
import unittest

from upper_pc.temperature import (
    ThermistorConfig,
    convert_temperature,
    load_thermistor_config,
)


class ThermistorConversionTests(unittest.TestCase):
    def test_supplied_probe_uses_zero_degree_anchor(self):
        config = ThermistorConfig()
        self.assertEqual(config.r0_ohms, 80154.2)
        self.assertEqual(config.t0_c, 0.0)
        self.assertEqual(config.beta_k, 2943.78)
        # Nearest ADC counts to -40, 0, 25, 150 and 200 deg C.
        for code, target, tolerance in (
            (1707, -40.0, 0.2), (1548, 0.0, 0.05),
            (1331, 25.0, 0.02), (260, 150.0, 0.1),
            (135, 200.0, 0.2),
        ):
            with self.subTest(code=code):
                reading = convert_temperature(code, config)
                self.assertAlmostEqual(reading.temperature_c, target, delta=tolerance)
        # Quantization at the upper boundary must not silently clamp to 200.
        high = convert_temperature(135)
        self.assertEqual(high.status, "out_of_range")
        self.assertGreater(high.temperature_c, 200)
        self.assertTrue(convert_temperature(136).valid)

    def test_user_room_readings_voltage_resistance_and_temperature(self):
        expected = (
            (1366, 1.00048828125, 36446.104589114206, 21.551059775943145),
            (1367, 1.001220703125, 36570.35848047085, 21.450683814159504),
            (1368, 1.001953125, 36695.27896995709, 21.350181114520126),
        )
        for code, voltage, resistance, temperature in expected:
            with self.subTest(code=code):
                reading = convert_temperature(code)
                self.assertTrue(reading.valid)
                self.assertAlmostEqual(reading.voltage_v, voltage, places=10)
                self.assertAlmostEqual(reading.resistance_ohms, resistance, places=6)
                self.assertAlmostEqual(reading.temperature_c, temperature, places=7)

    def test_measured_excitation_and_user_adc_reading(self):
        config = ThermistorConfig(excitation_v=1.3013)
        result = convert_temperature(1342, config)
        self.assertTrue(result.valid)
        self.assertAlmostEqual(result.temperature_c, 26.5314815967, places=7)
        self.assertEqual(result.voltage_v, 1342 * 3.0 / 4096)
        # Independent DMM reading acquired separately from the ADC.
        measured_r = 10000 * 0.9847 / (1.3013 - 0.9847)
        from_dmm = 1 / (math.log(measured_r / 80154.2) / 2943.78 + 1 / 273.15) - 273.15
        self.assertAlmostEqual(from_dmm, 26.3041642813, places=7)
        self.assertNotAlmostEqual(result.temperature_c, from_dmm, places=1)

    def test_supplied_table_agrees_with_beta_formula_and_adc_quantization(self):
        # These resistances are transcribed from the user's MF5804 table.
        # Its constant-beta inverse differs from the listed temperatures by
        # up to 0.301 deg C; quantizing the ADC adds its own error.
        config = ThermistorConfig()
        for target, resistance in (
            (-40, 510364.0443), (0, 80154.2), (20, 38394.1872),
            (50, 15100.7638), (100, 4450.635692),
            (150, 1750.963375), (200, 839.0472307),
        ):
            with self.subTest(target=target):
                table_inverse = 1 / (math.log(resistance / 80154.2) / 2943.78 + 1 / 273.15) - 273.15
                self.assertAlmostEqual(table_inverse, target, delta=0.31)
                voltage = config.excitation_v * resistance / (config.pullup_ohms + resistance)
                raw = round(voltage * 4096 / config.adc_full_scale_v)
                measured = convert_temperature(raw, config)
                self.assertAlmostEqual(measured.temperature_c, target, delta=0.55)

    def test_all_normal_codes_decrease_monotonically_without_gaps(self):
        samples = [(raw, convert_temperature(raw)) for raw in range(4096)]
        normal = [(raw, result.temperature_c) for raw, result in samples if result.valid]
        self.assertGreater(len(normal), 1500)
        for (code_a, temp_a), (code_b, temp_b) in zip(normal, normal[1:]):
            self.assertEqual(code_b, code_a + 1)
            self.assertGreater(temp_a, temp_b)

    def test_rail_diagnostics_do_not_fabricate_temperature(self):
        for raw in (0, 1, 2):
            result = convert_temperature(raw)
            self.assertEqual(result.status, "low_voltage")
            self.assertIsNone(result.temperature_c)
        for raw in (1739, 1740, 1741, 1742):
            result = convert_temperature(raw)
            self.assertEqual(result.status, "high_resistance")
            self.assertIsNone(result.temperature_c)
        for raw in (1743, 1780, 4095):
            result = convert_temperature(raw)
            self.assertEqual(result.status, "above_excitation")
            self.assertIsNone(result.temperature_c)

    def test_out_of_range_is_reported_without_clamping(self):
        result = convert_temperature(3)
        self.assertFalse(result.valid)
        self.assertEqual(result.status, "out_of_range")
        self.assertGreater(result.temperature_c, 200)
        cold = convert_temperature(1738, ThermistorConfig(min_c=-50))
        self.assertEqual(cold.status, "out_of_range")
        self.assertLess(cold.temperature_c, -50)

    def test_invalid_raw_values_are_rejected(self):
        for raw in (-1, 4096, True, False, 1367.0, float("nan"), "1367", None):
            with self.subTest(raw=raw):
                result = convert_temperature(raw)
                self.assertEqual(result.status, "invalid_adc")
                self.assertIsNone(result.temperature_c)
        self.assertEqual(convert_temperature(1367, None).status, "invalid_config")

    def test_invalid_configuration_values_are_rejected(self):
        for name, value in (
            ("adc_full_scale_v", 0), ("excitation_v", 0), ("excitation_v", 3.0),
            ("pullup_ohms", -1), ("r0_ohms", 0), ("beta_k", 0),
            ("t0_c", -273.15), ("min_c", -273.15), ("min_c", 200),
            ("max_c", -100), ("beta_k", float("nan")),
            ("excitation_v", float("inf")), ("pullup_ohms", True),
            ("t0_c", "0"),
        ):
            with self.subTest(name=name, value=value):
                with self.assertRaises(ValueError):
                    ThermistorConfig(**{name: value})

    def test_extreme_finite_configuration_fails_without_math_exception(self):
        for config in (
            ThermistorConfig(pullup_ohms=5e-324),
            ThermistorConfig(pullup_ohms=1e308),
            ThermistorConfig(beta_k=5e-324),
        ):
            reading = convert_temperature(1367, config)
            self.assertFalse(reading.valid)

    def test_excitation_calibration_affects_only_conversion(self):
        original = convert_temperature(1367)
        calibrated = convert_temperature(1367, ThermistorConfig(excitation_v=1.300))
        self.assertEqual(original.raw, calibrated.raw)
        self.assertEqual(original.voltage_v, calibrated.voltage_v)
        self.assertNotEqual(original.resistance_ohms, calibrated.resistance_ohms)
        self.assertGreater(calibrated.temperature_c, original.temperature_c)


class ThermistorConfigFileTests(unittest.TestCase):
    def test_missing_configuration_uses_nominal_values(self):
        with tempfile.TemporaryDirectory() as directory:
            config, error = load_thermistor_config(Path(directory) / "missing.json")
        self.assertEqual(config, ThermistorConfig())
        self.assertIsNone(error)

    def test_valid_utf8_bom_file_can_override_excitation(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "temperature_config.json"
            path.write_text(json.dumps({"excitation_v": 1.300}), encoding="utf-8-sig")
            config, error = load_thermistor_config(path)
        self.assertEqual(config.excitation_v, 1.300)
        self.assertEqual(config.t0_c, 0.0)
        self.assertIsNone(error)

    def test_malformed_existing_files_are_not_silently_replaced(self):
        for text in (
            "{", "[]", "null", '{"unknown": 1}', '{"beta_k": 0}',
            '{"excitation_v": true}', '{"r0_ohms": NaN}',
            '{"beta_k": Infinity}', '{"excitation_v": 1.2, "excitation_v": 1.3}',
        ):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "temperature_config.json"
                path.write_text(text, encoding="utf-8")
                config, error = load_thermistor_config(path)
                self.assertIsNone(config)
                self.assertTrue(error)

    def test_unreadable_path_returns_configuration_error(self):
        with tempfile.TemporaryDirectory() as directory:
            config, error = load_thermistor_config(Path(directory))
        self.assertIsNone(config)
        self.assertTrue(error)


if __name__ == "__main__":
    unittest.main()
