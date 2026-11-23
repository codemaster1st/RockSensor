"""MF5804 divider conversion, independent of the board's acquisition timing.

The supplied probe is 80154.2 ohms at 0 deg C, with beta 2943.78 K.
ADCREFP excitation is nominal: a physical calibration is still needed to
establish measurement accuracy. Rail diagnostics alone cannot identify a
disconnected probe with certainty.
"""
from __future__ import annotations

import json
import math
from dataclasses import dataclass, fields
from pathlib import Path


ADC_COUNTS = 4096
RAIL_MARGIN_CODES = 2


@dataclass(frozen=True)
class ThermistorConfig:
    adc_full_scale_v: float = 3.0
    excitation_v: float = 1.275
    pullup_ohms: float = 10000.0
    r0_ohms: float = 80154.2
    beta_k: float = 2943.78
    t0_c: float = 0.0
    min_c: float = -100.0
    max_c: float = 200.0

    def __post_init__(self) -> None:
        for field in fields(self):
            value = getattr(self, field.name)
            if isinstance(value, bool) or not isinstance(value, (int, float)):
                raise ValueError(f"{field.name} must be a finite number")
            if not math.isfinite(value):
                raise ValueError(f"{field.name} must be a finite number")
        for name in ("adc_full_scale_v", "excitation_v", "pullup_ohms", "r0_ohms", "beta_k"):
            if getattr(self, name) <= 0:
                raise ValueError(f"{name} must be positive")
        if self.excitation_v >= self.adc_full_scale_v:
            raise ValueError("excitation_v must be below adc_full_scale_v")
        if self.t0_c <= -273.15 or self.min_c <= -273.15:
            raise ValueError("temperature must be above absolute zero")
        if self.min_c >= self.max_c:
            raise ValueError("min_c must be below max_c")


@dataclass(frozen=True)
class TemperatureResult:
    raw: object
    voltage_v: float | None
    resistance_ohms: float | None
    temperature_c: float | None
    status: str

    @property
    def valid(self) -> bool:
        return self.status == "ok"


def convert_temperature(
    raw: int, config: ThermistorConfig = ThermistorConfig()
) -> TemperatureResult:
    """Convert an averaged 12-bit code; never clamp an invalid temperature."""
    if not isinstance(config, ThermistorConfig):
        return TemperatureResult(raw, None, None, None, "invalid_config")
    if isinstance(raw, bool) or not isinstance(raw, int) or not 0 <= raw < ADC_COUNTS:
        return TemperatureResult(raw, None, None, None, "invalid_adc")

    lsb_v = config.adc_full_scale_v / ADC_COUNTS
    voltage_v = raw * lsb_v
    margin_v = RAIL_MARGIN_CODES * lsb_v
    if raw <= RAIL_MARGIN_CODES:
        return TemperatureResult(raw, voltage_v, None, None, "low_voltage")
    if voltage_v > config.excitation_v + margin_v:
        return TemperatureResult(raw, voltage_v, None, None, "above_excitation")
    if voltage_v >= config.excitation_v - margin_v:
        return TemperatureResult(raw, voltage_v, None, None, "high_resistance")

    resistance_ohms = config.pullup_ohms * voltage_v / (config.excitation_v - voltage_v)
    if not math.isfinite(resistance_ohms) or resistance_ohms <= 0:
        return TemperatureResult(raw, voltage_v, None, None, "out_of_range")
    # Separate logarithms avoid an avoidable ratio underflow/overflow.
    inverse_kelvin = (
        1.0 / (config.t0_c + 273.15)
        + (math.log(resistance_ohms) - math.log(config.r0_ohms)) / config.beta_k
    )
    if not math.isfinite(inverse_kelvin) or inverse_kelvin <= 0:
        return TemperatureResult(raw, voltage_v, resistance_ohms, None, "out_of_range")
    temperature_c = 1.0 / inverse_kelvin - 273.15
    if not math.isfinite(temperature_c):
        return TemperatureResult(raw, voltage_v, resistance_ohms, None, "out_of_range")
    status = "ok" if config.min_c <= temperature_c <= config.max_c else "out_of_range"
    return TemperatureResult(raw, voltage_v, resistance_ohms, temperature_c, status)


def _unique_json_object(pairs: list[tuple[str, object]]) -> dict[str, object]:
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("duplicate configuration key")
        result[key] = value
    return result


def load_thermistor_config(path: Path) -> tuple[ThermistorConfig | None, str | None]:
    """Missing file uses nominal values; a malformed existing file fails visibly."""
    try:
        text = Path(path).read_text(encoding="utf-8-sig")
    except FileNotFoundError:
        return ThermistorConfig(), None
    except (OSError, UnicodeError):
        return None, "无法读取温度参数文件"
    try:
        payload = json.loads(text, object_pairs_hook=_unique_json_object)
        if not isinstance(payload, dict):
            raise ValueError("configuration must be an object")
        allowed = {field.name for field in fields(ThermistorConfig)}
        if set(payload) - allowed:
            raise ValueError("unknown configuration field")
        return ThermistorConfig(**payload), None
    except (TypeError, ValueError, OverflowError):
        return None, "温度参数文件格式或数值无效"
