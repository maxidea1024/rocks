#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <GraphView/GraphWireCurve.h>

namespace rocks::editor {

// 연결을 자르는 선의 두 끝이다(Docs/Design/NodeGraph 11.4.15절 GD-V128 — UE SGraphPanel wire
// slicing). start는 누른 점, end는 커서다.
struct GraphSliceLine {
    Vec2 start{};
    Vec2 end{};

    bool operator==(const GraphSliceLine&) const noexcept = default;
};

// 자르기 선이 연결선 curve와 만나는지다(curve를 그리는 것과 같은 선분으로 나눠 본다). 끝이 닿기만
// 해도 만난 것이다. 길이가 0인 선은 만나지 않는다. 두 값은 같은 좌표(패널)다. points는 선분 점을
// 담는 임시 목록이다.
//
// 사용 예:
//   Array<Vec2> points(allocator);
//   auto crossed = SliceCrossesWire(line, ComputeWireCurve(start, end), points);
//   if (crossed && crossed.Value()) { ... }
//
// 오류: FlattenWireCurve의 오류(비유한 제어점, 할당 실패).
ROCKS_GRAPHVIEW_API Result<bool> SliceCrossesWire(const GraphSliceLine& line,
                                                  const GraphWireCurve& curve,
                                                  Array<Vec2>& points) noexcept;

} // namespace rocks::editor
