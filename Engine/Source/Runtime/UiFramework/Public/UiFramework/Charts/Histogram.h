#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <UiFramework/Charts/ChartPoint.h>

namespace rocks::ui {

// 히스토그램 칸 수 상한이다.
inline constexpr usize MaxHistogramBins = 1u << 16;

// 히스토그램 칸 정하기다(Docs/Design/UiToolkit 30.3절): count(칸 수) 또는 width(칸 폭) 하나를
// 정한다.
struct HistogramBins {
    usize count = 0;
    double width = 0;
};

// 히스토그램 결과다: 칸마다 (칸 시작, 개수) 점(막대 시리즈 — barWidth = binWidth)과 세지 않은
// 값(비유한) 수다.
struct HistogramResult {
    double binWidth = 0;
    usize skipped = 0;
};

// values를 칸으로 센다(범위는 유한한 값의 최소·최대 — 최대는 마지막 칸에 든다). count·width가 둘 다
// 없거나 둘 다 있거나, 칸 수가 MaxHistogramBins를 넘으면 InvalidArgument다. 유한한 값이 없으면
// out은 비고 skipped만 센다.
//
// 사용 예:
//   Array<ChartPoint> bins(allocator);
//   auto made = BuildHistogram(samples, {.count = 40}, bins);
//   series.barWidth = made.Value().binWidth;
ROCKS_UIFRAMEWORK_API Result<HistogramResult>
BuildHistogram(Span<const double> values, HistogramBins bins, Array<ChartPoint>& out) noexcept;

} // namespace rocks::ui
