// 가지를 구부리고 부드럽게 한다(Docs/Design/Foliage 17.5절 — UE ApplyNoiseToSkeleton).
#include "PlantShaping.h"

#include "PlantBodyWork.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/PerlinNoise.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::plant {

namespace {

// 잡음이 되풀이되는 거리다. 씨앗은 그 안에서 읽는 자리를 민다.
constexpr double NoisePeriod = 256.0;
constexpr float SmoothStepsPerUnit = 10.0f;

// 세대가 같은 항목이 먼저다. 없으면 뒤의 세대에도 거는 앞 세대의 항목 가운데 가장 가까운 것이다.
const PlantShapingEntry* FindShaping(const Array<PlantShapingEntry>& entries,
                                     uint32 generation) noexcept {
    const PlantShapingEntry* nearest = nullptr;
    for (const PlantShapingEntry& entry : entries) {
        const uint32 first = static_cast<uint32>(entry.generation);
        if (first == generation) {
            return &entry;
        }

        if (first < generation && entry.affectsLaterGenerations &&
            (nearest == nullptr || entry.generation > nearest->generation)) {
            nearest = &entry;
        }
    }

    return nearest;
}

// 씨앗 0은 밀지 않는다.
Vec3d NoiseOffset(int32 seed) noexcept {
    if (seed == 0) {
        return Vec3d();
    }

    RandomStream stream(static_cast<uint64>(static_cast<uint32>(seed)));
    const double x = stream.NextFloat01();
    const double y = stream.NextFloat01();
    const double z = stream.NextFloat01();
    return Vec3d(x, y, z) * NoisePeriod;
}

// 세 통로의 잡음이다. 통로마다 읽는 자리를 옮긴 수는 UE와 같다.
Vec3 NoiseAt(const Vec3d& q) noexcept {
    return Vec3(math::PerlinNoise3D(q),
                math::PerlinNoise3D(Vec3d(q.y + 31.41, q.z + 159.27, q.x + 26.53)),
                math::PerlinNoise3D(Vec3d(q.z + 271.83, q.x + 182.84, q.y + 14.14)));
}

class BranchShaper {
public:
    explicit BranchShaper(PlantSkeleton& skeleton) noexcept
        : skeleton_(skeleton), before_(skeleton.points.GetAllocator()),
          smoothed_(skeleton.points.GetAllocator()) {
    }

    Result<void> Begin() noexcept {
        if (auto reserved = before_.TryReserve(skeleton_.points.Size()); !reserved) {
            return reserved;
        }

        for (const PlantPoint& point : skeleton_.points) {
            (void)before_.TryPushBack(point.position);
        }

        usize longest = 0;
        for (const PlantBranch& branch : skeleton_.branches) {
            longest = math::Max(longest, static_cast<usize>(branch.pointCount));
        }

        return smoothed_.TryResize(longest);
    }

    // 붙은 점이 움직인 만큼 가지를 옮긴다. 부모를 마친 뒤에 부른다.
    void Follow(const PlantBranch& branch) noexcept {
        if (branch.IsTrunk()) {
            return;
        }

        const Span<const uint32> points = skeleton_.PointsOf(branch);
        const Vec3 moved = Position(points[0]) - before_[points[0]];
        for (usize at = 1; at < points.Size(); ++at) {
            Position(points[at]) += moved;
        }
    }

    // 잡음은 옮기기 전의 자리에서 읽는다.
    void Bend(const PlantBranch& branch, const PlantShapingEntry& entry) noexcept {
        const Span<const uint32> points = skeleton_.PointsOf(branch);
        if (points.Size() < 2 || entry.noiseStrength == 0.0f) {
            return;
        }

        const Vec3d offset = NoiseOffset(entry.noiseSeed);
        for (usize at = FirstOwnPoint(branch); at < points.Size(); ++at) {
            const Vec3& ahead = before_[points[math::Min(at + 1, points.Size() - 1)]];
            const Vec3& behind = before_[points[at > 0 ? at - 1 : 0]];
            const Vec3 along = (ahead - behind).NormalizedOr(Vec3());
            const Vec3d place =
                Vec3d(before_[points[at]]) * static_cast<double>(entry.noiseFrequency) + offset;
            const Vec3 noise = NoiseAt(place);
            Position(points[at]) += (noise - along * Dot(noise, along)) * entry.noiseStrength;
        }
    }

    // 처음과 끝은 그대로 두고 안쪽의 점을 앞뒤와 평균한다.
    void Smooth(const PlantBranch& branch, float smoothness) noexcept {
        const Span<const uint32> points = skeleton_.PointsOf(branch);
        if (points.Size() < 3 || smoothness <= 0.0f) {
            return;
        }

        const int32 steps =
            math::Max(static_cast<int32>(math::Floor(smoothness * SmoothStepsPerUnit + 0.5f)), 1);
        const usize last = points.Size() - 1;
        for (int32 step = 0; step < steps; ++step) {
            for (usize at = 1; at < last; ++at) {
                smoothed_[at] =
                    (Position(points[at - 1]) + Position(points[at]) + Position(points[at + 1])) /
                    3.0f;
            }

            for (usize at = 1; at < last; ++at) {
                Position(points[at]) = smoothed_[at];
            }
        }
    }

private:
    Vec3& Position(uint32 point) noexcept {
        return skeleton_.points[point].position;
    }

    PlantSkeleton& skeleton_;
    // 점을 옮기기 전의 자리다.
    Array<Vec3> before_;
    Array<Vec3> smoothed_;
};

// 부모를 마친 뒤에 부른다.
void MeasureLengths(const PlantBranch& branch, PlantSkeleton& skeleton) noexcept {
    const Span<const uint32> points = skeleton.PointsOf(branch);
    for (usize at = 1; at < points.Size(); ++at) {
        const PlantPoint& before = skeleton.points[points[at - 1]];
        PlantPoint& point = skeleton.points[points[at]];
        const float section = Distance(before.position, point.position);
        point.lengthFromRoot = before.lengthFromRoot + section;
        point.lengthFromSeed = before.lengthFromSeed + section;
    }
}

} // namespace

Result<void> ShapePlantBranches(const PlantShapingSettings& settings, const PlantSkeletonTree& tree,
                                PlantSkeleton& skeleton) noexcept {
    bool isShaped = false;
    for (const PlantBranch& branch : skeleton.branches) {
        isShaped = isShaped || FindShaping(settings.entries, branch.generation) != nullptr;
    }

    if (!isShaped) {
        return Result<void>::Success();
    }

    BranchShaper shaper(skeleton);
    if (auto begun = shaper.Begin(); !begun) {
        return begun;
    }

    for (const uint32 index : tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        shaper.Follow(branch);
        if (const PlantShapingEntry* entry = FindShaping(settings.entries, branch.generation)) {
            shaper.Bend(branch, *entry);
            shaper.Smooth(branch, entry->smoothness);
        }

        MeasureLengths(branch, skeleton);
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
