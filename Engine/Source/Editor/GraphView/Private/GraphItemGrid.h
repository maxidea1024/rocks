#pragma once

#include <Core/Math/Rect.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <SpatialIndex/BoundsGrid2.h>

// 노드 층과 연결선 층이 쓰는 2D 격자다(Docs/Design/NodeGraph 11.4.16절 GD-V133·GD-V136). 좌표는
// 그래프 단위다.
namespace rocks::editor {

// 셀 한 변이다. 보통 노드(폭 150–300)와 이웃 노드 사이 연결선이 한두 칸에 든다.
inline constexpr double GraphItemGridCellSize = 512.0;

// 빈 격자를 만든다.
inline spatial::BoundsGrid2 MakeGraphItemGrid(Allocator& allocator) noexcept {
    auto created = spatial::BoundsGrid2::TryCreate({.cellSize = GraphItemGridCellSize}, allocator);
    if (!created) {
        // 설정이 상수라 틀릴 수 없다(만들기는 할당하지 않는다).
        platform::Fatal("The graph item grid configuration is invalid");
    }

    return Move(created.Value());
}

inline Box2<double> GraphItemBounds(const Box2<float>& box) noexcept {
    return Box2<double>({static_cast<double>(box.min.x), static_cast<double>(box.min.y)},
                        {static_cast<double>(box.max.x), static_cast<double>(box.max.y)});
}

} // namespace rocks::editor
