#include "PlantPointMixing.h"

#include <Core/Math/MathUtility.h>

// 마디 가운데에 놓을 점이다(Docs/Design/Foliage 17.5절).
namespace rocks::plant {

namespace {

int32 LerpCount(int32 from, int32 to, float along) noexcept {
    const float value = math::Lerp(static_cast<float>(from), static_cast<float>(to), along);
    return static_cast<int32>(math::Floor(value + 0.5f));
}

Vec3 LerpDirection(const Vec3& from, const Vec3& to, float along) noexcept {
    return Lerp(from, to, along).NormalizedOr(from);
}

} // namespace

PlantPoint MixPlantPoints(const PlantPoint& from, float fromRadius, const PlantPoint& to,
                          float along) noexcept {
    PlantPoint point;
    point.position = Lerp(from.position, to.position, along);
    point.radius = math::Lerp(fromRadius, to.radius, along);
    point.lengthFromRoot = math::Lerp(from.lengthFromRoot, to.lengthFromRoot, along);
    point.lengthFromSeed = math::Lerp(from.lengthFromSeed, to.lengthFromSeed, along);
    return point;
}

PlantBudGrowth MixPlantGrowth(const PlantBudGrowth& from, const PlantBudGrowth& own,
                              const PlantBudGrowth& to, float along) noexcept {
    PlantBudGrowth bud;
    bud.directions.apical = LerpDirection(own.directions.apical, to.directions.apical, along);
    bud.directions.axillary = LerpDirection(own.directions.axillary, to.directions.axillary, along);
    bud.directions.lightOptimal =
        LerpDirection(own.directions.lightOptimal, to.directions.lightOptimal, along);
    bud.directions.lightSuboptimal =
        LerpDirection(own.directions.lightSuboptimal, to.directions.lightSuboptimal, along);
    bud.directions.guide = LerpDirection(own.directions.guide, to.directions.guide, along);
    bud.directions.up = LerpDirection(own.directions.up, to.directions.up, along);

    const PlantBudDevelopment& first = own.development;
    const PlantBudDevelopment& last = to.development;
    bud.development.generation = LerpCount(first.generation, last.generation, along);
    bud.development.budAge = LerpCount(first.budAge, last.budAge, along);
    bud.development.branchAge = LerpCount(first.branchAge, last.branchAge, along);
    bud.development.ageSenescence = LerpCount(first.ageSenescence, last.ageSenescence, along);
    bud.development.lightSenescence = LerpCount(first.lightSenescence, last.lightSenescence, along);
    bud.development.relativeBudAge = LerpCount(first.relativeBudAge, last.relativeBudAge, along);

    const auto blend = [along](float a, float b) noexcept { return math::Lerp(a, b, along); };
    bud.hormones.apical = blend(from.hormones.apical, to.hormones.apical);
    bud.hormones.axillary = blend(from.hormones.axillary, to.hormones.axillary);
    bud.hormones.axillaryInhibition =
        blend(from.hormones.axillaryInhibition, to.hormones.axillaryInhibition);
    bud.hormones.radical = blend(from.hormones.radical, to.hormones.radical);
    bud.hormones.ethylene = blend(from.hormones.ethylene, to.hormones.ethylene);
    bud.hormones.cytokinin = blend(from.hormones.cytokinin, to.hormones.cytokinin);

    bud.light.available = blend(from.light.available, to.light.available);
    bud.light.resource = blend(from.light.resource, to.light.resource);
    bud.light.branch = blend(from.light.branch, to.light.branch);
    bud.light.collision = blend(from.light.collision, to.light.collision);

    bud.meristem.multiplier = blend(from.meristem.multiplier, to.meristem.multiplier);
    bud.meristem.inactive = blend(from.meristem.inactive, to.meristem.inactive);
    bud.meristem.daVinci = blend(from.meristem.daVinci, to.meristem.daVinci);
    bud.meristem.parentDot = blend(from.meristem.parentDot, to.meristem.parentDot);
    bud.meristem.degradation = blend(from.meristem.degradation, to.meristem.degradation);

    bud.seedRadius = blend(from.seedRadius, to.seedRadius);
    bud.seedRadiusRatio = blend(from.seedRadiusRatio, to.seedRadiusRatio);
    bud.status.isAxillary = true;
    bud.status.isTriggered = true;
    bud.status.numTriggered = 1;
    return bud;
}

} // namespace rocks::plant
