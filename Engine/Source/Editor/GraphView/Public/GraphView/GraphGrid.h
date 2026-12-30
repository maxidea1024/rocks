#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <GraphView/GraphViewTransform.h>

namespace rocks::editor {

// 격자 맞춤 크기다(그래프 단위 — UE UEditorStyleSettings::GridSnapSize 16).
inline constexpr float GraphGridSnapSize = 16.0f;
// 규칙선 주기다(칸 수 — UE "Graph.Panel.GridRulePeriod" 8).
inline constexpr int32 GraphGridRulePeriod = 8;
// 가장 작은 칸(패널 px)이다. 칸 × 배율이 이 값 이하이면 칸을 두 배로 한다(UE PaintBackgroundAsLines
// GraphSmallestGridSize 8).
inline constexpr float GraphGridSmallestCell = 8.0f;
// 원점선으로 보는 거리(패널 px)다(UE FMath::IsNearlyEqual 허용 오차 1).
inline constexpr float GraphGridOriginTolerance = 1.0f;
// 축마다 낼 수 있는 선 수 한도다(칸이 8 px 이상이라 이보다 넓은 패널은 계약 위반이다).
inline constexpr usize MaxGraphGridLinesPerAxis = 16384;

// 격자선 종류다(GD-V5 — 색은 GraphCanvasStyle).
enum class GraphGridLineKind : uint8 {
    Regular,
    Rule,
    Origin
};

// 격자선 하나다(패널 좌표). vertical이면 position은 x, 아니면 y다.
struct GraphGridLine {
    float position = 0;
    bool vertical = false;
    GraphGridLineKind kind = GraphGridLineKind::Regular;
};

// 지금 보기의 격자선을 out에 낸다(Docs/Design/NodeGraph 11.4절 GD-V5 — UE SNodePanel::
// PaintBackgroundAsLines 그대로: 가로선 먼저, 첫 선은 규칙선 자리, 원점선은 1 px 안). out은 먼저
// 비운다. 오류: 패널 크기가 유한한 0 이상이 아님 InvalidArgument, 축 선 수가
// MaxGraphGridLinesPerAxis를 넘음 InvalidArgument, 할당 실패 OutOfMemory(out은 일부만 찬다).
//
// 사용 예:
//   Array<GraphGridLine> lines(allocator);
//   if (auto made = ComputeGraphGridLines(view, size, lines); made) { ... 선을 그린다 ... }
ROCKS_GRAPHVIEW_API Result<void> ComputeGraphGridLines(const GraphViewTransform& view,
                                                       Vec2 panelSize,
                                                       Array<GraphGridLine>& out) noexcept;

} // namespace rocks::editor
