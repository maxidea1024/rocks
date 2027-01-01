// 줄기의 단면과 변위(Docs/Design/Foliage 20.2, 20.3절).
#include "PlantTrunkSurface.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 겉은 굵기의 이 몫보다 축에 가까워지지 않는다. 축을 넘으면 고리가 뒤집힌다.
constexpr float DeepestReach = 0.05f;

} // namespace

PlantRingReach::PlantRingReach(const PlantTrunkSurface& surface, const PlantBranch& branch,
                               uint32 generation, const Interval<float>& lengths) noexcept
    : surface_(surface),
      shape_(branch.IsTrunk() || surface.profile.isOnBranches ? surface.shape : nullptr),
      heights_(generation <= static_cast<uint32>(surface.displacement.lastGeneration)
                   ? surface.heights
                   : nullptr),
      lengths_(lengths) {
}

void PlantRingReach::OpenRing(float radius, float lengthFromRoot, uint32 divisions,
                              float uSpan) noexcept {
    radius_ = radius;
    spacing_ = 1.0 / divisions;
    if (shape_ != nullptr) {
        const float length = lengths_.Size();
        const float along = length > 0.0f
                                ? math::Clamp((lengthFromRoot - lengths_.min) / length, 0.0f, 1.0f)
                                : 0.0f;
        profileShare_ =
            math::Clamp(surface_.profile.falloff.EvaluateDeterministic(along), 0.0f, 1.0f);
    }

    if (heights_ != nullptr) {
        const PlantDisplacementSettings& settings = surface_.displacement;
        push_ = surface_.thickestRadius > 0.0f
                    ? settings.strength * radius / surface_.thickestRadius
                    : 0.0f;
        level_ = heights_->LevelFor(uSpan * settings.uvScale.x / static_cast<float>(divisions));
    }
}

float PlantRingReach::At(double turn, const Vec2& uv) const noexcept {
    float reach = radius_;
    if (shape_ != nullptr) {
        reach *= math::Lerp(1.0f, shape_->Around(turn, spacing_) * surface_.profile.scale,
                            profileShare_);
    }

    if (heights_ != nullptr) {
        const PlantDisplacementSettings& settings = surface_.displacement;
        const Vec2 place(uv.x * settings.uvScale.x, uv.y * settings.uvScale.y);
        reach += push_ * (heights_->Sample(place, level_) - settings.midpoint);
    }

    return math::Max(reach, radius_ * DeepestReach);
}

} // namespace rocks::plant
