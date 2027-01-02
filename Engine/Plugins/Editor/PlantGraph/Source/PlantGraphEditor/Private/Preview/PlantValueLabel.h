#pragma once

#include <Core/Math/Vector2.h>

namespace rocks::plant {

// 점 옆에 적는 수다.
struct PlantValueLabel {
    float value = 0.0f;
    // viewport의 물리 픽셀이고 글의 왼쪽 위가 놓인다.
    Vec2d pixel{};

    bool operator==(const PlantValueLabel& other) const noexcept = default;
};

} // namespace rocks::plant
