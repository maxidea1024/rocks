#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>

// 화살표와 그 위의 연결 노드의 자리를 두 상자에서 계산한다(Docs/Design/NodeGraph 11.4.23절 GD-V169,
// GD-V170 — UE FStateMachineConnectionDrawingPolicy,
// SGraphNodeAnimTransition::PositionBetweenTwoNodes). 모두 그래프 좌표다. 그래프 좌표로 비키고
// 줄이므로 보기의 배율은 몰라도 된다.
namespace rocks::editor {

// 선이 두 점을 이은 자리에서 옆으로 비키는 거리다. 반대로 가는 화살표와 겹치지 않는다.
inline constexpr float GraphArrowSideOffset = 6.0f;
// 화살촉의 반지름이고, 선의 두 끝을 상자에서 떼는 거리다.
inline constexpr float GraphArrowHeadRadius = 8.0f;
// 선은 화살촉과 겹쳐 짙어지지 않게 화살촉 쪽에서 반지름의 이만큼을 더 줄인다.
inline constexpr float GraphArrowHeadOverlap = 0.8f;
// 연결 노드의 가운데가 비키기 전의 선에서 떨어진 거리다.
inline constexpr float GraphArrowLinkOffset = 24.0f;

// 두 상자를 잇는 선이다. 비키거나 줄이지 않은 것이다.
struct GraphArrowPath {
    Vec2 start;
    Vec2 end;
    // 길이가 1이다. 두 점이 같으면 (1, 0)이다.
    Vec2 direction{1.0f, 0.0f};

    // 선이 비키고 연결 노드가 놓이는 쪽이다. 오른쪽으로 가는 선이면 위다.
    constexpr Vec2 Normal() const noexcept {
        return Vec2{direction.y, -direction.x};
    }
};

// 그리는 화살표다.
struct GraphArrowShape {
    // 두 끝이다. 다시 잇는 손잡이의 자리이고, tip은 화살촉의 가운데다.
    Vec2 start;
    Vec2 tip;
    // 선이 끝나는 자리다.
    Vec2 lineEnd;
    // 두 상자가 가까우면 선을 그릴 자리가 없다. 화살촉만 그린다.
    bool hasLine = false;
};

// 화살표 위에 나란히 놓는 연결 노드 하나다.
struct GraphPlacedLink {
    Guid node;
    int64 order = 0;
    Vec2 size;
    // 계산한 왼쪽 위다.
    Vec2 position;
};

// from에서 to로 가는 선이다. 두 상자의 가운데를 이은 선분의 가운데에서 각 상자의 변에 가장 가까운
// 점을 잇는다. 크기가 없는 상자는 점이다(잇는 중인 포인터).
GraphArrowPath ComputeGraphArrowPath(const Box2<float>& from, const Box2<float>& to) noexcept;

GraphArrowShape ComputeGraphArrowShape(const GraphArrowPath& path) noexcept;

// links를 차례(order, 같으면 id)대로 줄 세우고 path의 가운데에 나란히 놓는다. 첫째가 출발에 가깝다.
void PlaceGraphLinks(const GraphArrowPath& path, Span<GraphPlacedLink> links) noexcept;

} // namespace rocks::editor
