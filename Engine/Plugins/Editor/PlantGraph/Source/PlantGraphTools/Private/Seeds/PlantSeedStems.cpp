// Seed Generator 노드의 계산이다(Docs/Design/Foliage 15.4절 — UE PVSeedGenerator.cpp).
#include "../Growth/PlantRandom.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <PlantGraphTools/Seeds/PlantSeeding.h>

namespace rocks::plant {

namespace {

// 이웃으로 보는 거리(cm)와 수다(UE와 같다).
constexpr float SeedNeighborDistance = 200.0f;
constexpr uint32 MaxSeedNeighbors = 5;
// 이만큼의 씨앗마다 취소를 본다.
constexpr usize SeedsPerCancelCheck = 256;
// 이보다 짧은 방향은 없는 것으로 본다.
constexpr float ShortestLean = 1.0e-4f;

// 가까운 이웃들의 반대쪽이다. 이웃이 없으면 0이다.
Vec3 AwayFromNeighbors(const PlantSeeds& seeds, usize index) noexcept {
    const Vec3& own = seeds.points[index].position;
    Vec3 sum;
    uint32 count = 0;
    for (usize other = 0; other < seeds.points.Size() && count < MaxSeedNeighbors; ++other) {
        const Vec3 away = own - seeds.points[other].position;
        const float distance = away.Length();
        if (distance > 0.0f && distance < SeedNeighborDistance) {
            sum = sum + away / distance;
            ++count;
        }
    }

    return count > 0 ? sum / static_cast<float>(count) : sum;
}

// 씨앗 무리의 가운데와 거기서 가장 먼 씨앗까지의 거리다.
struct SeedCluster {
    Vec3 center;
    float extent = 0.0f;
};

SeedCluster MeasureSeeds(const PlantSeeds& seeds) noexcept {
    SeedCluster cluster;
    Vec3d sum;
    for (const PlantSeedPoint& seed : seeds.points) {
        sum = sum + Vec3d(seed.position);
    }

    cluster.center = Vec3(sum / static_cast<double>(seeds.points.Size()));
    for (const PlantSeedPoint& seed : seeds.points) {
        cluster.extent = math::Max(cluster.extent, Distance(seed.position, cluster.center));
    }

    return cluster;
}

PlantBudDirections LeanSeed(const PlantSeedSettings& settings, const PlantSeeds& seeds, usize index,
                            const SeedCluster& cluster) noexcept {
    const Vec3 up = Vec3::Up();
    const Vec3 outward = seeds.points[index].position - cluster.center;
    const float distance = outward.Length();
    const Vec3 fromCenter = outward.NormalizedOr(Vec3(), ShortestLean);
    // 섞는 몫이 0이면 이웃을 찾지 않는다. 씨앗이 많으면 찾는 데 오래 걸린다.
    const Vec3 fromNeighbors =
        settings.avoidanceBias > 0.0f ? AwayFromNeighbors(seeds, index) : Vec3();
    const Vec3 blended = Lerp(fromCenter, fromNeighbors, settings.avoidanceBias);
    const Vec3 lean = blended.NormalizedOr(Vec3(), ShortestLean);
    const bool hasLean = lean.LengthSquared() > 0.0f;
    Vec3 axillary = hasLean ? lean : Vec3(1.0f, 0.0f, 0.0f);

    PlantBudDirections directions;
    Vec3 side = Cross(axillary, up).NormalizedOr(Vec3(0.0f, -1.0f, 0.0f), ShortestLean);
    Vec3 apical = up;
    if (hasLean) {
        // 가운데의 씨앗은 avoidanceCenterReduction만큼 덜 기운다.
        const float reach = cluster.extent > 0.0f ? distance / cluster.extent : 1.0f;
        const Vec3 full = Lerp(up, lean, settings.avoidance);
        const Vec3 reduced = Lerp(up, full, math::Clamp(reach, 0.0f, 1.0f));
        apical =
            Lerp(full, reduced, settings.avoidanceCenterReduction).NormalizedOr(up, ShortestLean);
        const Quat turn = math::FindBetweenNormals(up, apical);
        axillary = turn.RotateVector(axillary);
        side = turn.RotateVector(side);
    }

    directions.apical = apical;
    directions.axillary = axillary;
    directions.lightOptimal = apical;
    directions.lightSuboptimal = apical;
    directions.guide = apical;
    directions.up = side;
    return directions;
}

} // namespace

Result<void> PlantSeedStems(const PlantSeedSettings& settings, const PlantSeeds& seeds,
                            PlantSkeleton& skeleton, const CancelToken& cancel) noexcept {
    skeleton.points.Clear();
    skeleton.growth.Clear();
    skeleton.branches.Clear();
    skeleton.branchPoints.Clear();
    skeleton.nextBudNumber = 1;
    skeleton.nextBranchNumber = 1;
    const usize count = seeds.points.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    if (auto sized = skeleton.points.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = skeleton.growth.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = skeleton.branches.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = skeleton.branchPoints.TryResize(count); !sized) {
        return sized;
    }

    float largest = 0.0f;
    for (const PlantSeedPoint& seed : seeds.points) {
        largest = math::Max(largest, seed.radius);
    }

    const SeedCluster cluster = MeasureSeeds(seeds);
    for (usize index = 0; index < count; ++index) {
        // 이웃을 찾는 시간은 씨앗 수의 제곱이다.
        if (index % SeedsPerCancelCheck == 0) {
            if (auto checked = cancel.CheckCancelled(); !checked) {
                return checked;
            }
        }

        const PlantSeedPoint& seed = seeds.points[index];
        const auto at = static_cast<uint32>(index);
        const uint32 number = at + 1;
        PlantPoint& point = skeleton.points[index];
        point.position = seed.position;
        point.radius = seed.radius;
        point.budNumber = number;

        PlantBudGrowth& bud = skeleton.growth[index];
        bud.directions = LeanSeed(settings, seeds, index, cluster);
        bud.hormones.apical = 1.0f;
        bud.hormones.axillary = 1.0f;
        bud.development.generation = 1;
        bud.development.relativeBudAge = 1;
        bud.meristem.multiplier = 1.0f;
        bud.status.isApicalMeristem = true;
        bud.status.isSeed = true;
        bud.status.isDormant = true;
        bud.seedRadius = seed.radius;
        bud.seedRadiusRatio = largest > 0.0f ? seed.radius / largest : 0.0f;

        bud.key = PlantLineageKey(number, PlantRandomUse::SeedKey);

        PlantBranch& branch = skeleton.branches[index];
        branch.number = number;
        branch.plantNumber = number;
        branch.firstPoint = at;
        branch.pointCount = 1;
        branch.key = bud.key;
        skeleton.branchPoints[index] = at;
    }

    skeleton.nextBudNumber = static_cast<uint32>(count) + 1;
    skeleton.nextBranchNumber = static_cast<uint32>(count) + 1;
    return Result<void>::Success();
}

} // namespace rocks::plant
