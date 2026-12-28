#include "AnimationPreviewFloor.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

Vec2d WrapOntoPreviewFloor(Vec2d at, double radius) noexcept {
    const double distance = math::Sqrt(at.x * at.x + at.y * at.y);
    if (radius <= 0.0 || !math::IsFinite(distance) || distance <= radius) {
        return at;
    }

    // 한 걸음이 지름보다 크면 바퀴를 뺀 나머지만 간다.
    const double inside = math::Fmod(distance - radius, radius * 2.0) - radius;
    return Vec2d(at.x / distance * inside, at.y / distance * inside);
}

} // namespace rocks::editor
