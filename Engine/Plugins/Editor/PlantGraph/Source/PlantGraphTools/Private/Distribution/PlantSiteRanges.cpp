// 자리의 값을 0–1로 늘이는 범위(Docs/Design/Foliage 17.14절).
#include "PlantSiteRanges.h"

#include "../Edits/PlantMeasures.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 취소를 보는 간격이다.
constexpr usize BranchesPerCheck = 256;

} // namespace

void PlantSiteRanges::Spread::Include(float value) noexcept {
    minimum = math::Min(minimum, value);
    maximum = math::Max(maximum, value);
}

float PlantSiteRanges::Spread::Fraction(float value) const noexcept {
    return maximum > minimum ? math::Clamp((value - minimum) / (maximum - minimum), 0.0f, 1.0f)
                             : 0.0f;
}

bool PlantSiteRanges::AllowsSite(const PlantBranchSpot& spot, float plant,
                                 float along) const noexcept {
    if (settings_.mode == PlantDistributionMode::Hormone) {
        return spot.ethylene <= settings_.hormone.ethyleneThreshold + EthyleneSlack;
    }

    const bool isOnPlant = settings_.parametric.spacingBasis == PlantDistributionBasis::Plant;
    return settings_.parametric.range.Contains(isOnPlant ? plant : along);
}

Result<void> PlantSiteRanges::Measure(const PlantSiteSource& source,
                                      const PlantBranchLengths& lengths,
                                      const CancelToken& cancel) noexcept {
    // Parametric의 늘인 비율은 range에서 바로 나온다.
    const bool needsGradients = settings_.mode == PlantDistributionMode::Hormone &&
                                UsesNormalizedGradients(settings_.orientation);
    if (!needsGradients && !settings_.conditions.HasActive()) {
        return Result<void>::Success();
    }

    if (auto sized = branches_.TryResize(source.skeleton.branches.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < branches_.Size(); ++index) {
        if (index % BranchesPerCheck == 0) {
            if (auto checked = cancel.CheckCancelled(); !checked) {
                return checked;
            }
        }

        const float length = lengths.lengths[index];
        if (!(length > 0.0f)) {
            continue;
        }

        const uint32 branch = static_cast<uint32>(index);
        const PlantBranchReader reader(source, lengths, branch);
        const bool isTrunk = source.skeleton.branches[index].IsTrunk();
        for (usize at = 0; at < reader.PointCount(); ++at) {
            const PlantBranchSpot spot = reader.PointAt(at);
            // 부모의 점은 부모에서 잰다.
            if (at > 0 || isTrunk) {
                light_.Include(spot.light);
                health_.Include(spot.health);
                height_.Include(spot.position.z);
                generation_.Include(spot.generation);
            }

            const float along = reader.Along(at) / length;
            const float plant = lengths.PlantGradient(branch, along);
            if (AllowsSite(spot, plant, along)) {
                plant_.Include(plant);
                radius_.Include(spot.radius);
                branches_[index].Include(along);
            }
        }
    }

    return Result<void>::Success();
}

PlantSiteGradients PlantSiteRanges::Gradients(uint32 branch, float plant,
                                              float along) const noexcept {
    PlantSiteGradients gradients;
    gradients.plant = plant;
    gradients.branch = along;
    if (settings_.mode == PlantDistributionMode::Parametric) {
        gradients.plantNormalized = FractionWithin(settings_.parametric.range, plant);
        gradients.branchNormalized = FractionWithin(settings_.parametric.range, along);
    } else if (!branches_.IsEmpty()) {
        gradients.plantNormalized = plant_.Fraction(plant);
        gradients.branchNormalized = branches_[branch].Fraction(along);
    }

    return gradients;
}

PlantConditionValues PlantSiteRanges::Conditions(const PlantBranchSpot& spot,
                                                 bool isTip) const noexcept {
    PlantConditionValues values;
    if (!settings_.conditions.HasActive()) {
        return values;
    }

    values.light = light_.Fraction(spot.light);
    values.radius = radius_.Fraction(spot.radius);
    values.upwardness = (math::Clamp(spot.frame.apical.z, -1.0f, 1.0f) + 1.0f) * 0.5f;
    values.isTip = isTip;
    values.health = health_.Fraction(spot.health);
    values.height = height_.Fraction(spot.position.z);
    values.generation = generation_.Fraction(spot.generation);
    return values;
}

} // namespace rocks::plant
