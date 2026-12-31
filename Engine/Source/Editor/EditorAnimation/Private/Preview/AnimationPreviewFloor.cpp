#include "AnimationPreviewFloor.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

Vec2d WrapOntoPreviewFloor(Vec2d at, double radius) noexcept {
    return PlaceOnPreviewFloor(at, radius).at;
}

PreviewFloorPlace PlaceOnPreviewFloor(Vec2d at, double radius) noexcept {
    const double distance = math::Sqrt(at.x * at.x + at.y * at.y);
    if (radius <= 0.0 || !math::IsFinite(distance) || distance <= radius) {
        return {.at = at};
    }

    // 한 걸음이 지름보다 크면 바퀴를 뺀 나머지만 간다.
    const double diameter = radius * 2.0;
    const double past = distance - radius;
    const double rest = math::Fmod(past, diameter);
    const double inside = rest - radius;
    return {.at = Vec2d(at.x / distance * inside, at.y / distance * inside),
            .laps = math::Round((past - rest) / diameter) + 1.0};
}

Vec2d PreviewFloorPath::Follow(Vec2d moved, double radius, bool isContinuous) noexcept {
    const PreviewFloorPlace place = PlaceOnPreviewFloor(moved, radius);
    const bool isResized = place.laps != 0.0 && radius != radius_;
    hasJumped_ = !isContinuous || !laps_ || *laps_ != place.laps || isResized;
    laps_ = place.laps;
    radius_ = radius;
    return place.at;
}

} // namespace rocks::editor
