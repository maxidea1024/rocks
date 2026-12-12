#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <GraphView/GraphViewTransform.h>

namespace rocks::editor {

// 전체 보기 여백이다(그래프 단위 — UE ZoomToFit의 상자 여백).
inline constexpr float GraphFitPadding = 25.0f;

// boxes(그래프 좌표 상자)가 패널에 들어오는 변환이다(Docs/Design/NodeGraph 11.4절 — UE ZoomToFit).
// 상자 합에 여백 GraphFitPadding을 더하고, 단계 0부터 1:1까지 처음 들어가지 않는 단계의 앞
// 단계(0 아래로는 내리지 않는다)를, 모두 들어가면 1:1을 고른다(UE는 1:1 앞 단계까지만 검사해 1:1이
// 넘쳐도 1:1을 고른다 — Rocks는 1:1도 검사한다). 상자 합의 가운데가 패널 가운데에 온다. 상자가
// 없거나 패널 크기가 양수가 아니면 비어 있다(부른 쪽은 보기를 바꾸지 않는다).
//
// 사용 예(Home):
//   if (auto fitted = FitGraphBox(nodeBoxes, panelSize)) { view = *fitted; }
ROCKS_GRAPHVIEW_API Optional<GraphViewTransform> FitGraphBox(Span<const Box2<float>> boxes,
                                                             Vec2 panelSize) noexcept;

} // namespace rocks::editor
