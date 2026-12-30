"""Per-frame sums of UE 5.8 Slate timers (Rocks UiToolkit 50.2 "UE 기준값").

Input: CSV from TimingInsights.ExportTimingEvents (ThreadName,TimerName,StartTime,EndTime,...),
clipped to the UiBudget region. Each target timer is bucketed into the frames of its own thread
(that thread's "Frame" timer intervals), nested or overlapping events of the same timer count once
(outer one), and the per-frame sums give p50, p95 and max (nearest rank).
"""
import bisect
import csv
import math
import sys

# (label, thread, timer names or a prefix ending with "*")
TARGETS = [
    ("Total Slate Tick Time", "GameThread", ["Total Slate Tick Time"]),
    ("Slate::Tick (Time and Widgets)", "GameThread", ["Slate::Tick (Time and Widgets)"]),
    ("Slate::Prepass", "GameThread", ["Slate::Prepass"]),
    ("Slate::DrawWindows", "GameThread", ["Slate::DrawWindows"]),
    ("Draw Window And Children Time", "GameThread", ["Draw Window And Children Time"]),
    ("Slate::Tick (Platform and Input)", "GameThread", ["Slate::Tick (Platform and Input)"]),
    ("Update Tooltip Time", "GameThread", ["Update Tooltip Time"]),
    ("Slate::DrawWindow_RenderThread", "RenderThread 0", ["Slate::DrawWindow_RenderThread"]),
    ("SlateDrawWindowsCommand", "RenderThread 0", ["SlateDrawWindowsCommand"]),
    ("SlateUI (GPU)", "GPU0-Graphics0", ["SlateUI*"]),
    ("Frame (GPU)", "GPU0-Graphics0", ["Frame"]),
]
FRAME_TIMER = "Frame"


def nearest_rank(sorted_values, fraction):
    rank = max(1, math.ceil(fraction * len(sorted_values)))
    return sorted_values[rank - 1]


def matches(timer, names):
    for name in names:
        if name.endswith("*"):
            if timer.startswith(name[:-1]):
                return True
        elif timer == name:
            return True
    return False


def main(path):
    threads = {thread for _, thread, _ in TARGETS}
    frames = {thread: [] for thread in threads}
    rows = {label: [] for label, _, _ in TARGETS}
    with open(path, newline="", encoding="utf-8") as handle:
        reader = csv.reader(handle)
        header = next(reader)
        column = {name: index for index, name in enumerate(header)}
        thread_col = column["ThreadName"]
        timer_col = column["TimerName"]
        start_col = column["StartTime"]
        end_col = column["EndTime"]
        for row in reader:
            thread = row[thread_col]
            if thread not in threads:
                continue
            timer = row[timer_col]
            if timer == FRAME_TIMER:
                frames[thread].append(float(row[start_col]))
            for label, wanted_thread, names in TARGETS:
                if thread == wanted_thread and matches(timer, names):
                    rows[label].append((float(row[start_col]), float(row[end_col])))
    for thread in sorted(threads):
        frames[thread].sort()
        print(f"frames on {thread}: {len(frames[thread])}")
    for label, thread, _ in TARGETS:
        starts = frames[thread]
        events = sorted(rows[label])
        if not starts or not events:
            print(f"{label} [{thread}]: no events")
            continue
        sums = [0.0] * len(starts)
        end = -1.0
        for start, stop in events:
            if start < end:
                continue
            end = stop
            index = bisect.bisect_right(starts, start) - 1
            if index < 0:
                continue
            sums[index] += (stop - start) * 1000.0
        # 첫·끝 프레임은 영역 경계에서 잘리므로 뺀다.
        measured = sorted(sums[1:-1])
        print(f"{label} [{thread}]: frames {len(measured)} p50 {nearest_rank(measured, 0.5):.3f} "
              f"p95 {nearest_rank(measured, 0.95):.3f} max {measured[-1]:.3f} mean "
              f"{sum(measured) / len(measured):.3f} ms")


if __name__ == "__main__":
    main(sys.argv[1])
