// Object Interaction 노드의 계산이다(Docs/Design/Foliage 16.9절 — UE PVObjectInteraction).
#include "../Growth/PlantGrowthState.h"
#include "PlantCutting.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Edits/PlantInteraction.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonRemoval.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

namespace {

// 이보다 작은 벡터는 방향이 없는 것으로 본다.
constexpr double ShortestInteractionWay = 1.0e-8;
// 면을 따라가는 몫이 이보다 작으면 곧장 부딪친 것으로 본다. 점의 자리가 float라 그 아래는 반올림의
// 흔적이다.
constexpr double HeadOnSlide = 1.0e-3;
// 옮긴 점이 면에서 떨어지는 가장 작은 거리(cm)와, 자리의 크기에 견준 몫이다. 반올림으로 면 안쪽에
// 놓이면 다음 마디가 면을 만나지 않는다.
constexpr double LeastColliderGap = 0.01;
constexpr double LeastColliderGapShare = 1.0e-6;
// 마디에서 이보다 앞에서 만나면 앞 점에서 만난 것으로 본다.
constexpr double TouchingFraction = 1.0e-4;
// 앞의 점이 덜 휘는 비율의 바탕이다(UE와 같다).
constexpr double SmoothnessBase = 1.1;

// 물체 하나로 선분을 쏜다.
class ColliderCaster {
public:
    struct Hit {
        bool isHit = false;
        // 선분에서의 비율이다.
        double fraction = 0.0;
        // 면을 뚫고 나가는지다. 아니면 들어간다.
        bool isLeaving = false;
        uint32 triangle = 0;
    };

    explicit ColliderCaster(const PlantCollider& collider) noexcept
        : mesh_(*collider.mesh), placement_(collider.placement) {
    }

    // 선분이 나가는(isLeaving) 또는 들어가는 첫 만남이다.
    Hit Cast(const Vec3& from, const Vec3& to, bool isLeaving) const noexcept {
        const Vec3d start = ToMesh(from);
        const TriangleBvhHit found = mesh_.Tree().ClosestHit(
            start, ToMesh(to) - start, isLeaving ? TriangleBvhSide::Back : TriangleBvhSide::Front);
        return found.triangle == TriangleBvhNoTriangle
                   ? Hit{}
                   : Hit{true, found.distance, isLeaving, found.triangle};
    }

    // 어느 쪽이든 첫 만남이다. 같은 자리면 들어가는 쪽이다.
    Hit Cast(const Vec3& from, const Vec3& to) const noexcept {
        const Hit entering = Cast(from, to, false);
        const Hit leaving = Cast(from, to, true);
        return leaving.isHit && (!entering.isHit || leaving.fraction < entering.fraction)
                   ? leaving
                   : entering;
    }

    // 면의 바깥을 보는 단위 벡터다. 고르지 않은 배율에서도 면에 수직이게 역전치로 옮긴다.
    Vec3d OutwardOf(uint32 triangle) const noexcept {
        const Vec3d facing = mesh_.FacingOf(triangle);
        return placement_.rotation.RotateVector(facing / placement_.scale)
            .NormalizedOr(Vec3d(0.0, 0.0, 1.0), ShortestInteractionWay);
    }

    // place에서 면에 곧장 부딪친 가지가 갈 쪽이다. 물체의 가운데에서 먼 쪽이 돌아가기 가깝다.
    Vec3d WayAround(const Vec3d& place, const Vec3d& outward) const noexcept {
        const Vec3d center =
            placement_.TransformPoint((Vec3d(mesh_.Min()) + Vec3d(mesh_.Max())) * 0.5);
        const Vec3d away = place - center;
        // 꼭 가운데면 월드의 축 가운데 면에 가장 나란한 것을 쓴다.
        const Vec3d size(math::Abs(outward.x), math::Abs(outward.y), math::Abs(outward.z));
        Vec3d axis(0.0, 0.0, 1.0);
        if (size.x <= size.y && size.x <= size.z) {
            axis = Vec3d(1.0, 0.0, 0.0);
        } else if (size.y <= size.z) {
            axis = Vec3d(0.0, 1.0, 0.0);
        }

        constexpr double CenterSize = 1.0e-3;
        const Vec3d fallback =
            (axis - outward * Dot(axis, outward)).NormalizedOr(axis, ShortestInteractionWay);
        return (away - outward * Dot(away, outward)).NormalizedOr(fallback, CenterSize);
    }

private:
    Vec3d ToMesh(const Vec3& point) const noexcept {
        // 배율은 미리 검사했다.
        auto local = placement_.TryInverseTransformPoint(Vec3d(point));
        return local ? local.Value() : Vec3d();
    }

    const PlantMesh& mesh_;
    const Transform3d& placement_;
};

// 가지들이 물체를 비켜 가게 점을 옮긴다. 부모부터 보므로, 가지가 부모를 따라 움직이는 만큼은 붙은
// 점이 움직인 만큼이다.
class ColliderAvoider {
public:
    ColliderAvoider(const PlantCollider& collider, const PlantSkeleton& source,
                    PlantSkeleton& skeleton) noexcept
        : caster_(collider), source_(source), skeleton_(skeleton),
          bent_(skeleton.points.GetAllocator()), smoothness_(collider.smoothness),
          falloff_(SmoothnessBase + (1.0 - static_cast<double>(collider.smoothnessStrength))) {
    }

    // 오류: 할당 실패.
    Result<void> Begin() noexcept {
        return bent_.TryResize(source_.points.Size());
    }

    void AvoidBranch(const PlantBranch& branch) noexcept {
        const Span<const uint32> points = source_.PointsOf(branch);
        // 아직 보지 않은 점이 함께 옮겨 갈 만큼이다.
        Vec3d shift = Vec3d(Position(points[0])) - Vec3d(OldPosition(points[0]));
        for (usize at = 1; at < points.Size(); ++at) {
            Position(points[at]) = Vec3(Vec3d(OldPosition(points[at])) + shift);
            const Vec3d offset = OffsetOf(points[at - 1], points[at]);
            if (offset == Vec3d()) {
                continue;
            }

            Position(points[at]) = Vec3(Vec3d(Position(points[at])) + offset);
            bent_[points[at]] = true;
            shift = shift + offset;
            Vec3d eased = offset;
            for (usize before = at; before > 1 && at - before < smoothness_;) {
                --before;
                eased = eased / falloff_;
                Position(points[before]) = Vec3(Vec3d(Position(points[before])) + eased);
                bent_[points[before]] = true;
            }
        }
    }

    // 움직인 마디의 길이와 눈의 방향을 다시 잰다. 부모부터 부른다.
    void MeasureBranch(const PlantBranch& branch) noexcept {
        const Span<const uint32> points = source_.PointsOf(branch);
        for (usize at = 1; at < points.Size(); ++at) {
            const PlantPoint& oldBefore = source_.points[points[at - 1]];
            const PlantPoint& old = source_.points[points[at]];
            const PlantPoint& before = skeleton_.points[points[at - 1]];
            PlantPoint& point = skeleton_.points[points[at]];
            const Vec3 oldWay = old.position - oldBefore.position;
            const Vec3 way = point.position - before.position;
            const bool isBent = bent_[points[at]];
            const float stretched = isBent ? way.Length() - oldWay.Length() : 0.0f;
            const auto measure = [&](float PlantPoint::* length) noexcept {
                const float longer = before.*length - oldBefore.*length + stretched;
                point.*length =
                    longer == 0.0f ? old.*length : math::Max(old.*length + longer, before.*length);
            };
            measure(&PlantPoint::lengthFromRoot);
            measure(&PlantPoint::lengthFromSeed);
            if (!isBent || !skeleton_.HasGrowth()) {
                continue;
            }

            const Quat turn = TurnBetween(oldWay, way);
            PlantBudDirections& ways = skeleton_.growth[points[at]].directions;
            for (Vec3* each : {&ways.apical, &ways.axillary, &ways.guide, &ways.up}) {
                *each = turn.RotateVector(*each);
            }
        }
    }

private:
    const Vec3& OldPosition(uint32 point) const noexcept {
        return source_.points[point].position;
    }

    Vec3& Position(uint32 point) noexcept {
        return skeleton_.points[point].position;
    }

    // before에서 point까지의 마디가 물체에 닿으면 point를 옮길 만큼이다. 안 닿으면 0이다.
    Vec3d OffsetOf(uint32 before, uint32 point) noexcept {
        const Vec3d from(Position(before));
        const Vec3d to(Position(point));
        const ColliderCaster::Hit hit = caster_.Cast(Position(before), Position(point));
        if (!hit.isHit) {
            return {};
        }

        const Vec3d segment = to - from;
        const double length = segment.Length();
        const Vec3d ray = segment.NormalizedOr(Vec3d(0.0, 0.0, 1.0), ShortestInteractionWay);
        const Vec3d outward = caster_.OutwardOf(hit.triangle);
        const double across = Dot(ray, outward);
        const Vec3d place = from + segment * hit.fraction;
        // 면을 따라가는 방향이다.
        const Vec3d ahead = hit.isLeaving ? ray : caster_.WayAround(place, outward);
        const Vec3d alongFace = (ray - outward * across).NormalizedOr(ahead, HeadOnSlide);
        const double gap = math::Max(static_cast<double>(skeleton_.points[before].radius),
                                     LeastColliderGap + place.Length() * LeastColliderGapShare);
        const double left = length * (1.0 - hit.fraction);
        const Vec3d wanted = place + alongFace * (left * (math::Abs(across) + 1.0)) + outward * gap;
        const Vec3d way =
            (wanted - from).NormalizedOr(Vec3d(0.0, 0.0, -1.0), ShortestInteractionWay);
        // 마디의 길이를 지키느라 wanted를 지나치면 면 안쪽에 닿을 수 있다. 그러면 면에서 gap만큼
        // 뜬 자리까지 옆으로 간다.
        const double rise = gap - Dot(from - place, outward);
        if (Dot(way, outward) * length >= rise) {
            return from + way * length - to;
        }

        if (rise >= length) {
            return from + outward * length - to;
        }

        const Vec3d aside =
            (ray - outward * across).NormalizedOr(caster_.WayAround(place, outward), HeadOnSlide);
        return from + outward * rise + aside * math::Sqrt(length * length - rise * rise) - to;
    }

    ColliderCaster caster_;
    const PlantSkeleton& source_;
    PlantSkeleton& skeleton_;
    // 점마다, 앞 점에서 그 점까지의 마디가 휘었는지다. 통째로 옮겨 간 마디는 길이와 방향이
    // 그대로다.
    Array<bool> bent_;
    usize smoothness_;
    double falloff_;
};

// 가지가 물체를 나가거나(TrimOutside) 들어가는 첫 자리에서 자른다. 남은 굵기에 곱한 비율이다.
float TrimBranch(const PlantCollider& collider, const PlantSkeleton& source,
                 const PlantSkeletonTree& tree, uint32 branch, PlantSkeleton& skeleton,
                 PlantRemovalMarks& marks) noexcept {
    const ColliderCaster caster(collider);
    const bool cutsLeaving = collider.mode == PlantColliderMode::TrimOutside;
    const Span<const uint32> points = source.PointsOf(source.branches[branch]);
    for (usize at = 1; at < points.Size(); ++at) {
        const ColliderCaster::Hit hit =
            caster.Cast(source.points[points[at - 1]].position, source.points[points[at]].position,
                        cutsLeaving);
        if (!hit.isHit) {
            continue;
        }

        if (hit.fraction > TouchingFraction) {
            return CutPlantBranch(source, tree, {branch, at, static_cast<float>(hit.fraction)},
                                  skeleton, marks);
        }

        if (at > 1) {
            return CutPlantBranch(source, tree, {branch, at - 1, 1.0f}, skeleton, marks);
        }

        // 첫 점에서 바로 잘리면 남는 것이 없다.
        marks.branches[branch] = true;
        break;
    }

    return 1.0f;
}

// 물체에 닿는 가지를 모두 자른다. 잘린 가지에 남은 가지들도 같은 비율로 가늘어진다(UE와 같다).
Result<void> TrimBranches(const PlantCollider& collider, const PlantSkeleton& source,
                          const PlantSkeletonTree& tree, PlantSkeleton& skeleton,
                          PlantRemovalMarks& marks, const CancelToken& cancel) noexcept {
    Array<float> ratios(source.points.GetAllocator());
    if (auto sized = ratios.TryResize(source.branches.Size()); !sized) {
        return sized;
    }

    for (const uint32 index : tree.Order()) {
        if (auto checked = cancel.CheckCancelled(); !checked) {
            return checked;
        }

        const PlantBranch& branch = source.branches[index];
        const float above = branch.IsTrunk() ? 1.0f : ratios[tree.Parent(index)];
        ratios[index] = above * TrimBranch(collider, source, tree, index, skeleton, marks);
        const Span<const uint32> points = source.PointsOf(branch);
        for (usize at = 1; above != 1.0f && at < points.Size(); ++at) {
            skeleton.points[points[at]].radius *= above;
        }
    }

    return Result<void>::Success();
}

// 물체에 닿는 가지를 모두 비켜 가게 한다.
Result<void> AvoidWithBranches(const PlantCollider& collider, const PlantSkeleton& source,
                               const PlantSkeletonTree& tree, PlantSkeleton& skeleton,
                               const CancelToken& cancel) noexcept {
    ColliderAvoider avoider(collider, source, skeleton);
    if (auto begun = avoider.Begin(); !begun) {
        return begun;
    }

    for (const uint32 index : tree.Order()) {
        if (auto checked = cancel.CheckCancelled(); !checked) {
            return checked;
        }

        avoider.AvoidBranch(source.branches[index]);
    }

    // 앞의 점이 모두 자리를 잡은 뒤에 잰다.
    for (const uint32 index : tree.Order()) {
        avoider.MeasureBranch(source.branches[index]);
    }

    return Result<void>::Success();
}

Result<void> InteractOnce(const PlantCollider& collider, PlantSkeleton& skeleton,
                          const CancelToken& cancel) noexcept {
    Allocator& allocator = skeleton.points.GetAllocator();
    PlantSkeletonTree tree(allocator);
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    if (auto built = tree.Build(skeleton, fault); !built) {
        return built;
    }

    PlantSkeleton made(allocator);
    if (auto copied = made.CopyFrom(skeleton); !copied) {
        return copied;
    }

    if (collider.mode == PlantColliderMode::Avoid) {
        if (auto avoided = AvoidWithBranches(collider, skeleton, tree, made, cancel); !avoided) {
            return avoided;
        }
    } else {
        PlantRemovalMarks marks(allocator);
        if (auto begun = marks.Begin(skeleton); !begun) {
            return begun;
        }

        if (auto trimmed = TrimBranches(collider, skeleton, tree, made, marks, cancel); !trimmed) {
            return trimmed;
        }

        if (auto removed =
                RemoveFromPlantSkeleton(made, tree, marks.points.View(), marks.branches.View());
            !removed) {
            return removed;
        }
    }

    skeleton = Move(made);
    return Result<void>::Success();
}

} // namespace

Result<void> InteractWithColliders(Span<const PlantCollider> colliders, PlantSkeleton& skeleton,
                                   const CancelToken& cancel) noexcept {
    for (const PlantCollider& collider : colliders) {
        if (collider.mesh == nullptr ||
            !collider.placement.TryInverseTransformPoint(Vec3d()).IsOk()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    PlantSkeleton made(skeleton.points.GetAllocator());
    if (auto copied = made.CopyFrom(skeleton); !copied) {
        return copied;
    }

    for (const PlantCollider& collider : colliders) {
        // 비었으면 자를 것도 없다.
        if (made.points.IsEmpty()) {
            break;
        }

        if (auto done = InteractOnce(collider, made, cancel); !done) {
            return done;
        }
    }

    skeleton = Move(made);
    return Result<void>::Success();
}

} // namespace rocks::plant
