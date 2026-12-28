#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>

namespace rocks {

// 정점 자리 low부터 high까지의 정점 모두를 덮는 사각형이다. 칸 계산이 int32를 넘지 않게 자른다.
inline TerrainVertexRect TerrainPatchVertexRect(const Vec2d& low, const Vec2d& high) noexcept {
    constexpr double Limit = 1073741824.0;
    const auto vertex = [](double value) noexcept {
        return static_cast<int32>(math::Clamp(value, -Limit, Limit));
    };
    return TerrainVertexRect{IntVec2{vertex(math::Floor(low.x)), vertex(math::Floor(low.y))},
                             IntVec2{vertex(math::Ceil(high.x)), vertex(math::Ceil(high.y))}};
}

} // namespace rocks
