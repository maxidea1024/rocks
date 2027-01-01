// 숲을 퍼뜨리는 계산에 쓰는 타입의 값(Docs/Design/Foliage 13.2절, 13.3절).
#include <FoliageTools/Spawn/FoliageSpawnTypeValues.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/FoliageType.h>

namespace rocks {

namespace {

// 씨앗의 밀도는 10 m 정사각형의 수다.
constexpr double FoliageSeedArea = 1000.0 * 1000.0;

} // namespace

Result<FoliageSpawnTypeValues> FoliageSpawnTypeValues::Capture(ObjectRegistry& registry,
                                                               const ObjectAccessContext& access,
                                                               const AssetId& asset,
                                                               const FoliageType& type) noexcept {
    using Out = Result<FoliageSpawnTypeValues>;
    if (auto valid = type.ValidateProcedural(); !valid) {
        return Out::Failure(valid.Error());
    }

    FoliageSpawnTypeValues values;
    if (auto copied = type.scaleCurve.TryFlattenInto(registry, access, values.scaleCurve);
        !copied) {
        return Out::Failure(copied.Error());
    }

    if (auto copied = type.falloffCurve.TryFlattenInto(registry, access, values.falloffCurve);
        !copied) {
        return Out::Failure(copied.Error());
    }

    values.useFalloffCurve = type.useFalloffCurve;
    values.asset = asset;
    values.collisionRadius = type.collisionRadius;
    values.shadeRadius = type.shadeRadius;
    values.numSteps = type.numSteps;
    values.initialSeedDensity = type.initialSeedDensity;
    values.averageSpreadDistance = type.averageSpreadDistance;
    values.spreadVariance = type.spreadVariance;
    values.seedsPerStep = type.seedsPerStep;
    values.distributionSeed = type.distributionSeed;
    values.maxInitialSeedOffset = type.maxInitialSeedOffset;
    values.canGrowInShade = type.canGrowInShade;
    values.spawnsInShade = type.spawnsInShade;
    values.maxInitialAge = type.maxInitialAge;
    values.maxAge = type.maxAge;
    values.overlapPriority = type.overlapPriority;
    values.proceduralScale = type.proceduralScale;
    return Out::Success(Move(values));
}

float FoliageSpawnTypeValues::ScaleAt(float age) const noexcept {
    const float ratio = maxAge > 0.0f ? math::Clamp(age / maxAge, 0.0f, 1.0f) : 1.0f;
    const float along = math::Clamp(
        scaleCurve.KeyCount() == 0 ? ratio : scaleCurve.EvaluateDeterministic(ratio), 0.0f, 1.0f);
    // 곱과 합을 나눠, 플랫폼마다 한 번에 계산하는지에 따라 끝자리가 달라지지 않게 한다.
    const float grown = (proceduralScale.max - proceduralScale.min) * along;
    return proceduralScale.min + grown;
}

float FoliageSpawnTypeValues::KeepChanceAt(float distance) const noexcept {
    if (!useFalloffCurve) {
        return 1.0f;
    }

    const float chance = falloffCurve.KeyCount() == 0
                             ? 1.0f - distance
                             : falloffCurve.EvaluateDeterministic(distance);
    return math::Clamp(chance, 0.0f, 1.0f);
}

float FoliageSpawnTypeValues::AgeAfter(float age, int32 steps) const noexcept {
    const float left = math::Floor(maxAge - age);
    return age + math::Max(0.0f, math::Min(static_cast<float>(steps), left));
}

float FoliageSpawnTypeValues::ReachRadius() const noexcept {
    return math::Max(collisionRadius, shadeRadius);
}

double FoliageSpawnTypeValues::LargestReach() const noexcept {
    return static_cast<double>(ReachRadius()) * static_cast<double>(proceduralScale.max);
}

uint64 FoliageSpawnTypeValues::SeedCount(double tileSize) const noexcept {
    const double density = static_cast<double>(initialSeedDensity);
    return static_cast<uint64>(
        math::Round(density * density * tileSize * tileSize / FoliageSeedArea));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
