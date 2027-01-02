// Gravity, Slope, Rotate Branches 노드의 계산이다(Docs/Design/Foliage 15.4절 — UE PVGravity,
// PVSlope, PVRotateBranches).
#include "PlantMeasures.h"
#include "PlantPointTurns.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/VectorUtility.h>
#include <Platform/PlatformMath.h>
#include <PlantGraphTools/Edits/PlantSkeletonEdits.h>

namespace rocks::plant {

namespace {

// 밝은 쪽의 길이가 이보다 짧으면 끝 쪽 점의 것을 쓴다(UE와 같은 값).
constexpr float ShortestLightDirection = 0.001f;
// gravity를 나누는 값이다(UE와 같다). 1이면 마디마다 10%까지 휜다.
constexpr float GravityUnit = 10.0f;
// 휘는 방향과 나란한 마디도 이만큼은 휜다.
constexpr float LeastAngleEffect = 0.1f;

// 점마다 밝은 쪽이다. 끝에서 뿌리로 가며 없는 점은 앞에서 본 것을 이어받는다.
Result<void> CollectLightDirections(const PlantSkeleton& skeleton, Array<Vec3>& out) noexcept {
    if (auto sized = out.TryResize(skeleton.points.Size()); !sized) {
        return sized;
    }

    for (const PlantBranch& branch : skeleton.branches) {
        const Span<const uint32> points = skeleton.PointsOf(branch);
        Vec3 last = Vec3::Up();
        for (usize at = points.Size(); at > 1; --at) {
            const uint32 point = points[at - 1];
            last = skeleton.growth[point].directions.lightOptimal.NormalizedOr(
                last, ShortestLightDirection);
            out[point] = last;
        }
    }

    return Result<void>::Success();
}

// 마디 하나가 더 도는 만큼이다. along은 지금 방향, toward는 휘는 방향이고 둘 다 길이가 1이다.
Quat GravityTurn(const PlantGravitySettings& settings, const Vec3& along, const Vec3& toward,
                 float thickness) noexcept {
    const float across = 1.0f - math::Abs(Dot(along, toward));
    const float least = math::Max(LeastAngleEffect, 1.0f - settings.angleCorrection);
    const float angleEffect = math::Lerp(least, 1.0f, math::Clamp(across, 0.0f, 1.0f));
    const float amount = settings.gravity / GravityUnit * (1.0f - thickness) * angleEffect;
    auto bent = Lerp(along, toward, amount).TryNormalize();
    return bent ? math::FindBetweenNormals(along, bent.Value()) : Quat::Identity();
}

Interval<float> RadiusRange(const PlantSkeleton& skeleton) noexcept {
    Interval<float> range(skeleton.points[0].radius, skeleton.points[0].radius);
    for (const PlantPoint& point : skeleton.points) {
        range.min = math::Min(range.min, point.radius);
        range.max = math::Max(range.max, point.radius);
    }

    return range;
}

// 밑동에서 가장 먼 점까지의 직선 거리를 식물의 줄기 색인 자리에 쓴다.
Result<void> MeasureReach(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                          Array<uint32>& trunks, Array<float>& reach) noexcept {
    const usize count = skeleton.branches.Size();
    auto sized = trunks.TryResize(count);
    if (sized) {
        sized = reach.TryResize(count);
    }

    if (!sized) {
        return sized;
    }

    for (const uint32 index : tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        const uint32 trunk = branch.IsTrunk() ? index : trunks[tree.Parent(index)];
        trunks[index] = trunk;
        const Vec3 base = skeleton.points[skeleton.PointsOf(skeleton.branches[trunk])[0]].position;
        for (const uint32 point : skeleton.PointsOf(branch)) {
            reach[trunk] = math::Max(reach[trunk], Distance(skeleton.points[point].position, base));
        }
    }

    return Result<void>::Success();
}

float BlendGradients(const PlantRotateBranchesSettings& settings, float alongPlant,
                     float alongBranch) noexcept {
    switch (settings.gradientBlend) {
    case PlantGradientBlend::Multiply:
        return alongPlant * alongBranch;
    case PlantGradientBlend::Add:
        return math::Clamp(alongPlant + alongBranch, -1.0f, 1.0f);
    case PlantGradientBlend::Min:
        return math::Min(alongPlant, alongBranch);
    case PlantGradientBlend::Max:
        return math::Max(alongPlant, alongBranch);
    case PlantGradientBlend::Lerp:
        break;
    }

    return math::Lerp(alongPlant, alongBranch, settings.branchGradientBias);
}

bool IsTurningGeneration(const PlantRotateBranchesSettings& settings, int32 generation) noexcept {
    return generation >= settings.startGeneration &&
           (settings.generationCount == 0 ||
            generation < settings.startGeneration + settings.generationCount);
}

// 가지 하나를 부모 둘레로 돌리는 만큼이다.
class BranchTurner {
public:
    BranchTurner(const PlantRotateBranchesSettings& settings, const PlantSkeletonTree& tree,
                 const PlantSkeleton& skeleton, Span<const float> gradient) noexcept
        : settings_(settings), tree_(tree), skeleton_(skeleton), gradient_(gradient),
          random_(static_cast<uint64>(static_cast<uint32>(settings.randomSeed))) {
    }

    // branch는 줄기가 아니다. sign은 붙은 점까지 와서 뒤집힌 방향이다. 범위 밖의 가지는 난수를 쓰지
    // 않는다.
    Quat TurnOf(uint32 branch, float sign) noexcept {
        const Span<const uint32> points = skeleton_.PointsOf(skeleton_.branches[branch]);
        if (points.Size() < 2 ||
            !IsTurningGeneration(settings_, skeleton_.growth[points[1]].development.generation)) {
            return Quat::Identity();
        }

        float angle = math::DegreesToRadians(settings_.rotation * sign);
        if (settings_.randomness > 0.0f) {
            angle +=
                random_.NextFloatInRange(-math::Pi<float>, math::Pi<float>) * settings_.randomness;
        }

        angle *= Multiplier(branch, points[0]);
        auto turn = Quat::TryFromAxisAngle(skeleton_.growth[points[0]].directions.apical, angle);
        return turn ? turn.Value() : Quat::Identity();
    }

private:
    float Multiplier(uint32 branch, uint32 attach) const noexcept {
        const Span<const uint32> above =
            skeleton_.PointsOf(skeleton_.branches[tree_.Parent(branch)]);
        const Interval<float> range(skeleton_.points[above[0]].lengthFromRoot,
                                    skeleton_.points[above[above.Size() - 1]].lengthFromRoot);
        const float alongBranch = FractionWithin(range, skeleton_.points[attach].lengthFromRoot);
        return BlendGradients(settings_, settings_.plantGradient.Evaluate(1.0f - gradient_[attach]),
                              settings_.branchGradient.Evaluate(alongBranch));
    }

    const PlantRotateBranchesSettings& settings_;
    const PlantSkeletonTree& tree_;
    const PlantSkeleton& skeleton_;
    Span<const float> gradient_;
    RandomStream random_;
};

} // namespace

Result<void> BendPlantByGravity(const PlantGravitySettings& settings, const PlantSkeletonTree& tree,
                                PlantSkeleton& skeleton) noexcept {
    const bool isPhototropic = settings.mode == PlantBendMode::Phototropic;
    if (skeleton.points.IsEmpty()) {
        return Result<void>::Success();
    }

    if (isPhototropic && !skeleton.HasGrowth()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto direction = settings.direction.TryNormalize();
    if (settings.gravity == 0.0f || (!isPhototropic && !direction)) {
        return Result<void>::Success();
    }

    Array<Vec3> light(skeleton.points.GetAllocator());
    if (isPhototropic) {
        if (auto collected = CollectLightDirections(skeleton, light); !collected) {
            return collected;
        }
    }

    PlantPointTurns turns(skeleton);
    if (auto begun = turns.Begin(); !begun) {
        return begun;
    }

    const Interval<float> radii = RadiusRange(skeleton);
    for (const uint32 index : tree.Order()) {
        const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[index]);
        Quat total = turns.Rotation(points[0]);
        for (usize at = 1; at < points.Size(); ++at) {
            const uint32 point = points[at];
            auto along =
                total.RotateVector(turns.OldPosition(point) - turns.OldPosition(points[at - 1]))
                    .TryNormalize();
            if (along) {
                total = GravityTurn(settings, along.Value(),
                                    isPhototropic ? light[point] : direction.Value(),
                                    FractionWithin(radii, skeleton.points[point].radius)) *
                        total;
            }

            turns.Turn(points[at - 1], point, total);
            total = turns.Rotation(point);
        }
    }

    turns.TurnDirections();
    return Result<void>::Success();
}

Result<void> TiltPlantOnSlope(const PlantSlopeSettings& settings, const PlantSkeletonTree& tree,
                              PlantSkeleton& skeleton) noexcept {
    if (settings.slopeAngle == 0.0f || skeleton.points.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    Array<uint32> trunks(allocator);
    Array<float> reach(allocator);
    if (auto measured = MeasureReach(skeleton, tree, trunks, reach); !measured) {
        return measured;
    }

    PlantPointTurns turns(skeleton);
    if (auto begun = turns.Begin(); !begun) {
        return begun;
    }

    // 기우는 축이다. slopeDirection이 0이면 +X 쪽으로 기운다.
    const float heading = math::DegreesToRadians(settings.slopeDirection);
    const Vec3 axis = Quat::FromUnitAxisAngle(Vec3::Up(), heading).RotateVector(Vec3::UnitY());
    const float angle = math::DegreesToRadians(settings.slopeAngle);
    for (const uint32 index : tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        const uint32 trunk = trunks[index];
        const Vec3 base = turns.OldPosition(skeleton.PointsOf(skeleton.branches[trunk])[0]);
        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            const float away = Distance(turns.OldPosition(points[at]), base);
            const float upright =
                reach[trunk] > 0.0f ? math::Clamp(1.0f - away / reach[trunk], 0.0f, 1.0f) : 1.0f;
            const Quat turn = Quat::FromUnitAxisAngle(
                axis, angle * platform::PlatformMath::Pow(upright, settings.bendStrength));
            if (at == 0) {
                turns.TurnRoot(settings.pivot == PlantSlopePivot::Origin ? Vec3::Zero() : base,
                               points[at], turn);
            } else {
                turns.Turn(points[at - 1], points[at], turn);
            }
        }
    }

    turns.TurnDirections();
    return Result<void>::Success();
}

Result<void> RotatePlantBranches(const PlantRotateBranchesSettings& settings,
                                 const PlantSkeletonTree& tree, PlantSkeleton& skeleton) noexcept {
    if (skeleton.points.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!skeleton.HasGrowth()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (settings.rotation == 0.0f && settings.randomness == 0.0f) {
        return Result<void>::Success();
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    Array<float> gradient(allocator);
    Array<float> signs(allocator);
    if (auto measured = MeasurePlantGradient(skeleton, tree, gradient); !measured) {
        return measured;
    }

    if (auto sized = signs.TryResize(skeleton.points.Size()); !sized) {
        return sized;
    }

    PlantPointTurns turns(skeleton);
    if (auto begun = turns.Begin(); !begun) {
        return begun;
    }

    // 축은 돌기 전의 방향이다. 눈의 방향은 맨 끝에 한꺼번에 돌린다.
    BranchTurner turner(settings, tree, skeleton, gradient.View());
    for (const uint32 index : tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        const Span<const uint32> children = tree.Children(index);
        float sign = branch.IsTrunk() ? 1.0f : signs[points[0]];
        Quat total = turns.Rotation(points[0]);
        if (!branch.IsTrunk()) {
            total = total * turner.TurnOf(index, sign);
        }

        usize child = 0;
        // 첫 점에 붙은 가지는 이 가지의 것이 아니라 부모와 나눠 쓰는 점의 방향을 따른다.
        while (!branch.IsTrunk() && child < children.Size() &&
               tree.AttachIndex(children[child]) == 0) {
            ++child;
        }

        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            if (at > 0) {
                turns.Turn(points[at - 1], points[at], total);
            }

            const usize firstChild = child;
            while (child < children.Size() && tree.AttachIndex(children[child]) == at) {
                ++child;
            }

            if (settings.alternate && child > firstChild) {
                sign = -sign;
            }

            signs[points[at]] = sign;
        }
    }

    turns.TurnDirections();
    return Result<void>::Success();
}

} // namespace rocks::plant
