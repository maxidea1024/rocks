#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>
#include <FoliageTools/Spawn/FoliageTileSimulation.h>
#include <TestSupport/Test.h>

// 숲을 퍼뜨리는 시험이 나눠 쓰는 값이다(Docs/Design/Foliage 13.3절, 13.4절).
namespace rocks::test::foliage_spawn {

// 자라지도 퍼지지도 않는 종류다. 시험마다 볼 값만 바꾼다. number가 에셋의 번호다.
inline FoliageSpawnTypeValues MakeSpawnType(uint64 number, float radius) noexcept {
    FoliageSpawnTypeValues type;
    type.asset.value.low = number;
    type.collisionRadius = radius;
    type.shadeRadius = radius;
    type.initialSeedDensity = 4.0f;
    type.maxAge = 10.0f;
    return type;
}

// 세 단계 동안 자라고 퍼지는 종류다. 다 자라면 두 배가 된다.
inline FoliageSpawnTypeValues MakeSpreadingType(uint64 number, float radius) noexcept {
    FoliageSpawnTypeValues type = MakeSpawnType(number, radius);
    type.initialSeedDensity = 1.5f;
    type.numSteps = 3;
    type.seedsPerStep = 3;
    type.averageSpreadDistance = 50.0f;
    type.spreadVariance = 150.0f;
    type.maxInitialAge = 3.0f;
    type.maxAge = 5.0f;
    type.proceduralScale = Interval<float>{1.0f, 2.0f};
    return type;
}

inline FoliageSpawnPlan MakeSpawnPlan(double tileSize, uint32 uniqueTiles = 4) noexcept {
    FoliageSpawnPlan plan;
    plan.randomSeed = 42;
    plan.tileSize = tileSize;
    plan.uniqueTiles = uniqueTiles;
    return plan;
}

inline bool AddSpawnType(FoliageSpawnPlan& plan, FoliageSpawnTypeValues&& type) noexcept {
    return plan.AddType(Move(type)).IsOk();
}

inline double PlantDistance(const FoliageSpawnPlant& a, const FoliageSpawnPlant& b) noexcept {
    return (a.place - b.place).Length();
}

// 두 식물이 함께 살 수 없을 만큼 가까운지다. 제품 코드와 따로, 규칙의 글대로 잰다.
inline bool CannotShare(const FoliageSpawnPlan& plan, const FoliageSpawnPlant& a,
                        const FoliageSpawnPlant& b) noexcept {
    constexpr double Tolerance = 0.05;
    const FoliageSpawnTypeValues& first = plan.types[a.type];
    const FoliageSpawnTypeValues& second = plan.types[b.type];
    const double distance = PlantDistance(a, b) + Tolerance;
    if (distance < static_cast<double>(first.collisionRadius * a.scale) +
                       static_cast<double>(second.collisionRadius * b.scale)) {
        return true;
    }

    const bool shaded = distance < static_cast<double>(first.shadeRadius * a.scale) +
                                       static_cast<double>(second.shadeRadius * b.scale);
    return shaded && !first.canGrowInShade && !second.canGrowInShade;
}

inline bool SamePlant(const FoliageSpawnPlant& a, const FoliageSpawnPlant& b) noexcept {
    return a.key == b.key && a.type == b.type && a.age == b.age && a.scale == b.scale &&
           a.place == b.place;
}

inline bool SamePlants(Span<const FoliageSpawnPlant> a, Span<const FoliageSpawnPlant> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!SamePlant(a[index], b[index])) {
            return false;
        }
    }

    return true;
}

inline usize CountOf(Span<const FoliageSpawnPlant> plants, uint32 type) noexcept {
    usize count = 0;
    for (const FoliageSpawnPlant& plant : plants) {
        count += plant.type == type ? 1 : 0;
    }

    return count;
}

} // namespace rocks::test::foliage_spawn

#endif // ROCKS_WITH_EDITOR_DATA
