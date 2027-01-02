#pragma once

#include "HlodStandInState.h"

#include <Core/Math/Shapes.h>

namespace rocks {
class PrimitiveComponent;
class World;
} // namespace rocks

namespace rocks::detail {

// 대신의 Component 하나를 상태 색 상자로 이번 프레임에 그린다: Shown 초록, Preparing 노랑, Hidden
// 회색.
void DrawHlodStandIn(World& world, const PrimitiveComponent& component,
                     HlodStandInState state) noexcept;

// 이어받을 대신을 기다리며 남겨 둔 셀의 내용 상자를 그린다.
void DrawHeldCell(World& world, const Box<double>& contentBounds) noexcept;

} // namespace rocks::detail
