// 식물을 키우는 시험들이 함께 쓰는 것이다(Docs/Design/Foliage 16.11절).
#pragma once

#include "PlantSkeletonTestSupport.h"

#include <Core/Move.h>
#include <PlantGraphTools/Growth/PlantGrowing.h>
#include <PlantGraphTools/Seeds/PlantSeeding.h>

#include <cstdio>

namespace rocks::test::plant_growing {

using namespace plant;
using plant_skeleton::TestAllocator;

inline bool NearlyEqual(float a, float b, float tolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

inline bool NearlyEqual(const Vec3& a, const Vec3& b, float tolerance) noexcept {
    return (a - b).Length() <= tolerance;
}

// 자리마다 씨앗 하나를 심는다.
inline void PlantSeedsAt(PlantSkeleton& skeleton, Span<const Vec3> places,
                         float radius = 1.0f) noexcept {
    PlantSeeds seeds(TestAllocator());
    for (const Vec3& place : places) {
        PlantSeedPoint seed;
        seed.position = place;
        seed.radius = radius;
        (void)seeds.points.TryPushBack(seed);
    }

    REQUIRE(PlantSeedStems({}, seeds, skeleton));
}

inline void PlantSeed(PlantSkeleton& skeleton) noexcept {
    const Vec3 place[] = {Vec3()};
    PlantSeedsAt(skeleton, place);
}

// 어디서나 value인 곡선으로 바꾼다.
inline void SetFlat(TangentCurve& curve, float value) noexcept {
    TangentCurve flat(TestAllocator());
    (void)flat.TryAddKey(0.0f, value);
    curve = Move(flat);
}

// 끝눈은 늘 자라고 곁눈은 자라지 않으며, 빛과 무게와 쇠퇴가 없는 설정이다. 시험은 여기서 볼 것만
// 켠다.
inline PlantGrowerSettings PlainSettings() noexcept {
    PlantGrowerSettings settings(TestAllocator());
    SetFlat(settings.growth.apicalGradient, 2.0f);
    SetFlat(settings.growth.axillaryGradient, -1.0f);
    settings.trunkPhototropism.apical = 0.0f;
    settings.trunkPhototropism.axillary = 0.0f;
    settings.gravity.force = 0.0f;
    settings.foliage.density = 0;
    settings.isSenescent = false;
    return settings;
}

// 곁눈도 늘 자라게 한다.
inline void GrowAllSides(PlantGrowerSettings& settings) noexcept {
    SetFlat(settings.growth.axillaryGradient, 2.0f);
}

// 두 뼈대가 비트까지 같다.
inline bool IsSamePlant(const PlantSkeleton& a, const PlantSkeleton& b) noexcept {
    if (a.points.Size() != b.points.Size() || a.branches.Size() != b.branches.Size() ||
        a.branchPoints.Size() != b.branchPoints.Size() || a.nextBudNumber != b.nextBudNumber ||
        a.nextBranchNumber != b.nextBranchNumber) {
        return false;
    }

    bool isSame = true;
    for (usize at = 0; at < a.points.Size(); ++at) {
        isSame &= a.points[at] == b.points[at] && a.growth[at] == b.growth[at];
    }

    for (usize at = 0; at < a.branches.Size(); ++at) {
        isSame &= a.branches[at] == b.branches[at];
    }

    for (usize at = 0; at < a.branchPoints.Size(); ++at) {
        isSame &= a.branchPoints[at] == b.branchPoints[at];
    }

    return isSame;
}

inline bool KeepsRules(const PlantSkeleton& skeleton) noexcept {
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    return tree.Build(skeleton, fault) && fault == PlantSkeletonFault::None;
}

inline void Grow(const PlantGrowerSettings& settings, PlantSkeleton& skeleton) noexcept {
    REQUIRE(GrowPlants(settings, {}, skeleton));
    REQUIRE(KeepsRules(skeleton));
}

} // namespace rocks::test::plant_growing
