// 줄기의 단면과 변위(Docs/Design/Foliage 20.2, 20.3절).
#include "PlantTrunkSurface.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 겉은 굵기의 이 몫보다 축에 가까워지지 않는다. 축을 넘으면 고리가 뒤집힌다.
constexpr float DeepestReach = 0.05f;

} // namespace

PlantRingReach::PlantRingReach(const PlantTrunkSurface& surface,
                               const PlantBranchMaterial& material, const PlantBranch& branch,
                               uint32 generation, const Interval<float>& lengths) noexcept
    : surface_(surface),
      shape_(branch.IsTrunk() || surface.profile.isOnBranches ? surface.shape : nullptr),
      lengths_(lengths) {
    const PlantDisplacementSettings& settings = surface.displacement;
    if (generation > static_cast<uint32>(settings.lastGeneration)) {
        return;
    }

    if (settings.source == PlantDisplacementSource::BarkSheet) {
        // 띠의 원본을 바로 읽는다. 띠에 보이는 것과 같은 자리다.
        if (material.slice != nullptr) {
            heights_ = material.slice->heights.Get();
            uSpan_ = material.slice->tilesAround;
            vScale_ = material.slice->tilesAlong;
        }

        return;
    }

    heights_ = surface.heights;
    uStart_ = (static_cast<float>(generation) - 1.0f + material.uRange.min) * settings.uvScale.x;
    uSpan_ = material.uRange.Size() * settings.uvScale.x;
    vScale_ = settings.uvScale.y;
}

void PlantRingReach::OpenRing(float radius, float lengthFromRoot, uint32 divisions) noexcept {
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
        level_ = heights_->LevelFor(uSpan_ / static_cast<float>(divisions));
    }
}

float PlantRingReach::At(double turn, float across, float v) const noexcept {
    float reach = radius_;
    if (shape_ != nullptr) {
        reach *= math::Lerp(1.0f, shape_->Around(turn, spacing_) * surface_.profile.scale,
                            profileShare_);
    }

    if (heights_ != nullptr) {
        const Vec2 place(uStart_ + across * uSpan_, v * vScale_);
        reach += push_ * (heights_->Sample(place, level_) - surface_.displacement.midpoint);
    }

    return math::Max(reach, radius_ * DeepestReach);
}

} // namespace rocks::plant
