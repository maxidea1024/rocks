// Scale과 Recompute Radius 노드의 계산이다(Docs/Design/Foliage 15.4절 — UE PVScale,
// PVRecomputePointScale).
#include "PlantMeasures.h"

#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Edits/PlantSkeletonEdits.h>

namespace rocks::plant {

namespace {

// 가지 끝이 가늘어지는 굵기(cm)다(UE와 같다).
constexpr float TipRadius = 0.01f;
// 0으로 나누지 않게 하는 가장 짧은 길이다.
constexpr float ShortestTaperLength = 1.0e-8f;

// 곡선과 배율을 곱한 굵기다. 음수나 비유한 값은 0이다.
float TaperedRadius(const TangentCurve& profile, float gradient, float base) noexcept {
    const float radius = profile.Evaluate(gradient) * base;
    return math::IsFinite(radius) ? math::Max(radius, 0.0f) : 0.0f;
}

// 가지 하나의 굵기를 뿌리에서 끝으로 가늘어지게 잇는다. 너무 가파르게 떨어지거나 다시 굵어지는 점은
// 버리고 앞뒤의 점 사이로 채운다.
class TaperSmoother {
public:
    TaperSmoother(PlantSkeleton& skeleton, const PlantBranch& branch, float tolerance) noexcept
        : skeleton_(skeleton), points_(skeleton.PointsOf(branch)), isTrunk_(branch.IsTrunk()),
          tolerance_(tolerance) {
    }

    void Smooth() noexcept {
        if (points_.Size() < 2) {
            return;
        }

        usize at = Start();
        while (at + 1 < points_.Size()) {
            usize next = FindNext(at);
            if (next == points_.Size()) {
                next = points_.Size() - 1;
                // 이미 더 가는 가지의 끝을 굵게 하지 않는다.
                Radius(next) = math::Min(TipRadius, Radius(at));
            }

            Fill(at, next);
            at = next;
        }
    }

private:
    float& Radius(usize at) noexcept {
        return skeleton_.points[points_[at]].radius;
    }

    float Length(usize at) const noexcept {
        return skeleton_.points[points_[at]].lengthFromRoot;
    }

    // 잇기를 시작할 점이다. 가지의 첫 점은 부모의 것이라, 그 점이 더 가늘 때만 거기서 시작한다.
    usize Start() noexcept {
        const usize own = isTrunk_ ? 0 : 1;
        if (!isTrunk_ && Radius(0) > 0.0f && Radius(0) < Radius(1)) {
            return 0;
        }

        usize at = own;
        while (at < points_.Size() && !(Radius(at) > 0.0f)) {
            ++at;
        }

        // 굵기가 있는 점이 없으면 그대로 시작한다.
        if (at == points_.Size()) {
            return own;
        }

        for (usize before = own; before < at; ++before) {
            Radius(before) = Radius(at);
        }

        return at;
    }

    // at 다음으로 믿을 수 있는 점이다. 없으면 점의 수다.
    usize FindNext(usize at) noexcept {
        const float current = Radius(at);
        const float remaining =
            math::Max(Length(points_.Size() - 1) - Length(at), ShortestTaperLength);
        // 끝의 굵기보다 가는 가지는 0까지 가늘어지는 것으로 본다.
        const float tip = current > TipRadius ? TipRadius : 0.0f;
        const float steepest = tolerance_ * (current - tip) / remaining;
        for (usize next = at + 1; next < points_.Size(); ++next) {
            const float radius = Radius(next);
            const float away = math::Max(Length(next) - Length(at), ShortestTaperLength);
            if (radius > 0.0f && radius <= current && (current - radius) / away <= steepest) {
                return next;
            }
        }

        return points_.Size();
    }

    void Fill(usize from, usize to) noexcept {
        const Interval<float> range(Length(from), Length(to));
        for (usize at = from + 1; at < to; ++at) {
            Radius(at) = math::Lerp(Radius(from), Radius(to), FractionWithin(range, Length(at)));
        }
    }

    PlantSkeleton& skeleton_;
    Span<const uint32> points_;
    bool isTrunk_;
    float tolerance_;
};

// 식물마다 가장 굵은 값에 배율을 곱한 밑동 굵기를 점마다 쓴다.
Result<void> CollectThickest(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                             float scale, Array<float>& out) noexcept {
    Array<float> thickest(skeleton.points.GetAllocator());
    auto sized = thickest.TryResize(skeleton.branches.Size());
    if (sized) {
        sized = out.TryResize(skeleton.points.Size());
    }

    if (!sized) {
        return sized;
    }

    // 자식이 부모보다 뒤이므로 거꾸로 돌면 줄기에 그 식물의 가장 굵은 값이 모인다.
    for (usize at = tree.Order().Size(); at > 0; --at) {
        const uint32 index = tree.Order()[at - 1];
        for (const uint32 point : skeleton.PointsOf(skeleton.branches[index])) {
            thickest[index] = math::Max(thickest[index], skeleton.points[point].radius);
        }

        if (const uint32 parent = tree.Parent(index); parent != PlantSkeletonTree::NoBranch) {
            thickest[parent] = math::Max(thickest[parent], thickest[index]);
        }
    }

    for (const uint32 index : tree.Order()) {
        if (const uint32 parent = tree.Parent(index); parent != PlantSkeletonTree::NoBranch) {
            thickest[index] = thickest[parent];
        }

        for (const uint32 point : skeleton.PointsOf(skeleton.branches[index])) {
            out[point] = thickest[index] * scale;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ScalePlant(const PlantScaleSettings& settings, const PlantSkeletonTree& tree,
                        PlantSkeleton& skeleton) noexcept {
    if (settings.scale == 1.0f) {
        return Result<void>::Success();
    }

    Array<Vec3> bases(skeleton.points.GetAllocator());
    if (auto sized = bases.TryResize(skeleton.branches.Size()); !sized) {
        return sized;
    }

    const float scale = settings.scale;
    for (const uint32 index : tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        bases[index] =
            branch.IsTrunk() ? skeleton.points[points[0]].position : bases[tree.Parent(index)];
        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            PlantPoint& point = skeleton.points[points[at]];
            point.position = bases[index] + (point.position - bases[index]) * scale;
            point.radius *= scale;
            point.lengthFromRoot *= scale;
            point.lengthFromSeed *= scale;
        }
    }

    return Result<void>::Success();
}

Result<void> RecomputePlantRadius(const PlantRadiusSettings& settings,
                                  const PlantSkeletonTree& tree, PlantSkeleton& skeleton) noexcept {
    if (settings.mode == PlantRadiusMode::SmoothTaper) {
        for (const uint32 index : tree.Order()) {
            TaperSmoother(skeleton, skeleton.branches[index], settings.taperTolerance).Smooth();
        }

        return Result<void>::Success();
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    Array<float> gradient(allocator);
    Array<float> bases(allocator);
    if (auto measured = MeasurePlantGradient(skeleton, tree, gradient); !measured) {
        return measured;
    }

    const bool isScaled = settings.mode == PlantRadiusMode::ScaleThickest;
    if (isScaled) {
        if (auto collected = CollectThickest(skeleton, tree, settings.radiusScale, bases);
            !collected) {
            return collected;
        }
    }

    for (usize index = 0; index < skeleton.points.Size(); ++index) {
        skeleton.points[index].radius = TaperedRadius(
            settings.taperProfile, gradient[index], isScaled ? bases[index] : settings.trunkRadius);
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
