#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/ViewDesc.h>

namespace rocks::render {

class PostCanvasText;
struct PolyteFallbackRows;
struct PolyteStatistics;

// 시각화에 쓸 글자의 재료다.
struct PolyteVisualizationLabels {
    PolyteVisualization mode = PolyteVisualization::None;
    // 칠한 화면의 크기다. Overview의 칸을 나눈다.
    IntVec2 size;
    // null이면 그 줄을 쓰지 않는다. fallbacks는 Fallback만 쓴다.
    const PolyteStatistics* statistics = nullptr;
    const PolyteFallbackRows* fallbacks = nullptr;
};

// 종류의 이름, 색의 뜻, 통계를 왼쪽 위에 더하고, Overview면 칸마다 이름을 더한다(Docs/Design/Polyte
// 6.5절). 더한 줄 수를 준다.
//
// 사용 예:
//   PostCanvasText labels;
//   (void)AddPolyteVisualizationLabels(labels, {mode, targetSize, &statistics, &fallbacks});
ROCKS_RENDERER_API uint32 AddPolyteVisualizationLabels(
    PostCanvasText& canvas, const PolyteVisualizationLabels& labels) noexcept;

} // namespace rocks::render
