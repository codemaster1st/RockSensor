from __future__ import annotations

from bisect import bisect_left, bisect_right
from dataclasses import dataclass


PLOT_WINDOW_POINTS = 2000


@dataclass(frozen=True)
class PlotWindow:
    x_values: list[int]
    channels: list[list[int]]
    axis_min: int
    axis_max: int
    page_index: int
    page_count: int
    total_points: int


def plot_page_count(max_sample_index: int, window_points: int = PLOT_WINDOW_POINTS) -> int:
    if window_points <= 0:
        raise ValueError("window_points must be positive")
    if max_sample_index <= window_points:
        return 1
    remaining_points = max_sample_index - window_points
    return 1 + (remaining_points + window_points - 1) // window_points


def select_plot_window(
    x_values: list[int],
    channels: list[list[int]],
    page_index: int | None = None,
    window_points: int = PLOT_WINDOW_POINTS,
) -> PlotWindow:
    if window_points <= 0:
        raise ValueError("window_points must be positive")

    if not x_values:
        return PlotWindow(
            x_values=[],
            channels=[[] for _ in channels],
            axis_min=1,
            axis_max=window_points,
            page_index=0,
            page_count=1,
            total_points=0,
        )

    display_x = [sample_index + 1 for sample_index in x_values]
    max_sample_index = display_x[-1]
    page_count = plot_page_count(max_sample_index, window_points)
    if page_index is None:
        page_index = page_count - 1
    page_index = max(0, min(page_index, page_count - 1))

    axis_min = 1 if page_index == 0 else page_index * window_points
    axis_max = window_points if page_index == 0 else axis_min + window_points
    start = bisect_left(display_x, axis_min)
    end = bisect_right(display_x, axis_max)

    return PlotWindow(
        x_values=display_x[start:end],
        channels=[channel[start:end] for channel in channels],
        axis_min=axis_min,
        axis_max=axis_max,
        page_index=page_index,
        page_count=page_count,
        total_points=len(x_values),
    )
