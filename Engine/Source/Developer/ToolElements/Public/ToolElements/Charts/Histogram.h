#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <ToolElements/Charts/ChartPoint.h>
#include <ToolElements/Charts/HistogramBins.h>
#include <ToolElements/Charts/HistogramResult.h>

namespace rocks::ui {

// 히스토그램 칸 수 상한이다.
inline constexpr usize MaxHistogramBins = 1u << 16;

// values를 칸으로 센다: out은 칸마다 (칸 시작, 개수) 점이다(막대 시리즈 — barWidth = binWidth).
// 범위는 bins.min·max(정했으면) 또는 유한한 값의 최소·최대이고, 최대는 마지막 칸에 든다. 비유한·
// 범위 밖 값은 세지 않고 skipped로 센다. count·width가 둘 다 없거나 둘 다 있거나, 칸 수가
// MaxHistogramBins를 넘거나, 범위가 반쪽·비유한·거꾸로(min ≥ max)면 InvalidArgument다. 셀 값이
// 없으면 out은 비고 skipped만 센다.
//
// 사용 예:
//   Array<ChartPoint> bins(allocator);
//   auto made = BuildHistogram(samples, {.count = 40}, bins);
//   series.barWidth = made.Value().binWidth;
ROCKS_TOOLELEMENTS_API Result<HistogramResult>
BuildHistogram(Span<const double> values, HistogramBins bins, Array<ChartPoint>& out) noexcept;

} // namespace rocks::ui
