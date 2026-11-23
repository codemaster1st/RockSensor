from __future__ import annotations

from collections import deque
from threading import Lock


class WaveformBuffer:
    def __init__(self, max_points: int = 20000, channel_count: int = 4) -> None:
        self._lock = Lock()
        self._x = deque(maxlen=max_points)
        self._channels = [deque(maxlen=max_points) for _ in range(channel_count)]
        self._next_index = 0

    def clear(self) -> None:
        with self._lock:
            self._x.clear()
            for channel in self._channels:
                channel.clear()
            self._next_index = 0

    def append(
        self, channel_values: list[list[int]], start_index: int | None = None
    ) -> None:
        if not channel_values:
            return

        count = len(channel_values[0])
        if count == 0:
            return

        with self._lock:
            if start_index is None:
                start_index = self._next_index
            self._x.extend(range(start_index, start_index + count))
            self._next_index = start_index + count

            for index, channel in enumerate(self._channels):
                if index < len(channel_values):
                    channel.extend(channel_values[index])

    def snapshot(self) -> tuple[list[int], list[list[int]]]:
        with self._lock:
            return list(self._x), [list(channel) for channel in self._channels]

