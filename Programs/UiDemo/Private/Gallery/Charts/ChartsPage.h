#pragma once

#include "../GalleryGrid.h"
#include "ChartsStatus.h"

#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Charts/FlameChart.h>
#include <ToolElements/Charts/Sparkline.h>
#include <ToolElements/Charts/XYChart.h>

// 차트 탭이다(Docs/Design/UiToolkit 16.2·30.5절 — Rocks 추가, UE Trace Insights 대응). 행: 선·영역
// (사인 + 잡음 10만 점 — 화소 열 줄이기), 막대·히스토그램(정규 분포 1만 표본 → 40칸), 산점(2천 점)·
// 계단, sparkline 셋, flame chart(가짜 프레임 트랙 둘 — 깊이 8, 구간 약 5만 개), 상태
// 글자(고름·범위).
namespace rocks::ui::gallery {

inline constexpr usize ChartsSparkCount = 3;
inline constexpr usize ChartsFlameTracks = 2;
inline constexpr usize ChartsFlameDepth = 8;

// 견본 자료다(차트가 빌린다 — 페이지가 차트보다 오래 산다).
struct ChartsData {
    explicit ChartsData(Allocator& allocator) noexcept
        : wave(allocator), trend(allocator), histogram(allocator), scatter(allocator),
          steps(allocator), sparks{Array<ChartPoint>(allocator), Array<ChartPoint>(allocator),
                                   Array<ChartPoint>(allocator)},
          events(allocator), spans(allocator) {
    }

    Array<ChartPoint> wave;
    Array<ChartPoint> trend;
    Array<ChartPoint> histogram;
    double binWidth = 1.0;
    Array<ChartPoint> scatter;
    Array<ChartPoint> steps;
    Array<ChartPoint> sparks[ChartsSparkCount];
    // flame 구간: 트랙 × 깊이 순서의 배열과 그 Span 목록이다.
    Array<Array<FlameEvent>> events;
    Array<Span<const FlameEvent>> spans;
};

struct ChartsPage {
    // 차트가 빌린 자료다 — 맨 앞에 두어 차트(root 이하)보다 나중에 풀린다.
    UniquePtr<ChartsData> data;
    SharedPtr<Element> root;
    UniquePtr<GalleryGrid> grid;
    SharedPtr<XYChart> line;
    SharedPtr<XYChart> bars;
    SharedPtr<FlameChart> flame;
    SharedPtr<ChartsStatus> status;
};

Result<ChartsPage> BuildChartsPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
