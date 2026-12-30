// 포인터를 따라 도는 각도(Docs/Design/Terrain 8.9.4절 — UE LandscapeEdModeBrushes.cpp:1590–1610).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <TerrainTools/Brush/TerrainBrushDirection.h>

namespace rocks {

void TerrainBrushDirection::Move(const Vec2d& position, double time) noexcept {
    if (!math::IsFinite(position.x) || !math::IsFinite(position.y) || !math::IsFinite(time)) {
        return;
    }

    if (!position_) {
        position_ = position;
        time_ = time;
        return;
    }

    const Vec2d moved = position - *position_;
    if (moved.x * moved.x + moved.y * moved.y < MinDistance * MinDistance) {
        return;
    }

    const double target = math::Atan2(-moved.y, moved.x);
    const double along = math::Clamp(FollowRate * (time - time_), 0.0, 1.0);
    angle_ = math::UnwindRadians(angle_ + math::FindDeltaAngleRadians(angle_, target) * along);
    position_ = position;
    time_ = time;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
