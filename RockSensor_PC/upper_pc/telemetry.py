from __future__ import annotations

import time
from collections.abc import Callable

from .protocol import SegmentTelemetry, TemperatureVoltageReading
from .temperature import ThermistorConfig, convert_temperature


def historical_measurements(
    reading: SegmentTelemetry | None,
    temperature_config: ThermistorConfig | None,
) -> tuple[float | None, float | None]:
    """Convert a segment's stored raw values using the active calibration."""
    if reading is None or not reading.valid:
        return None, None
    temperature = (
        convert_temperature(reading.temperature_raw, temperature_config)
        if temperature_config is not None else None
    )
    return (
        reading.battery_mv / 1000,
        temperature.temperature_c if temperature is not None and temperature.valid else None,
    )


class TelemetryState:
    """Latest low-rate readings, with freshness based only on successful ADC updates."""

    def __init__(
        self,
        clock: Callable[[], float] = time.monotonic,
        *,
        temperature_config: ThermistorConfig | None = None,
        temperature_config_error: str | None = None,
    ) -> None:
        self.clock = clock
        self.temperature_config = temperature_config or ThermistorConfig()
        self.temperature_config_error = temperature_config_error
        self.stale_after_s = 3.0
        self.connected = False
        self.valid = False
        self.battery_mv = 0
        self.temperature_raw = 0
        self.last_success: float | None = None
        self.last_update_ok: bool | None = None

    def set_connected(self, connected: bool) -> None:
        if connected:
            # Reopening a port can connect another device. Do not reuse its predecessor.
            self.valid = False
            self.last_success = None
            self.last_update_ok = None
        self.connected = connected

    def update(self, reading: TemperatureVoltageReading) -> None:
        if not self.connected:
            return
        self.valid = reading.valid
        self.last_update_ok = reading.updated
        if reading.valid:
            self.battery_mv = reading.battery_mv
            self.temperature_raw = reading.temperature_raw
        if reading.updated:
            self.last_success = self.clock()
        elif not reading.valid:
            self.last_success = None

    def display(self) -> tuple[str, str, str]:
        voltage = f"{self.battery_mv / 1000:.2f} V" if self.valid else "-- V"
        temperature = self._display_temperature()
        if not self.connected:
            status = "已断开；缓存值" if self.valid else "已断开"
        elif not self.valid:
            status = "读取失败／无有效数据" if self.last_update_ok is False else "等待首次有效数据"
        elif self.last_success is None:
            status = "本次未更新；缓存采样时间未知"
        else:
            age = max(0.0, self.clock() - self.last_success)
            age_text = f"上次成功 {age:.1f} 秒前"
            if self.last_update_ok is False:
                status = f"本次读取失败／未更新；{age_text}"
            elif age > self.stale_after_s:
                status = f"数据已过时；{age_text}"
            else:
                status = f"有效；{age_text}"
        return voltage, temperature, status

    def _display_temperature(self) -> str:
        if self.temperature_config_error:
            return "-- ℃（配置错误）"
        if not self.valid:
            return "-- ℃"
        result = convert_temperature(self.temperature_raw, self.temperature_config)
        if result.valid:
            return f"{result.temperature_c:.1f} ℃"
        reason = {
            "low_voltage": "低压／疑似短路",
            "high_resistance": "高阻／疑似开路",
            "above_excitation": "输入超激励",
            "out_of_range": "超换算范围",
            "invalid_adc": "原码异常",
            "invalid_config": "配置错误",
        }[result.status]
        return f"-- ℃（{reason}）"
