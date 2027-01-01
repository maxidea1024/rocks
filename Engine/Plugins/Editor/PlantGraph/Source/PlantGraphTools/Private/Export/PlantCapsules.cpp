// 충돌 캡슐을 놓는다(Docs/Design/Foliage 19.6절).
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Export/PlantCapsules.h>

namespace rocks::plant {

namespace {

class CapsuleBuilder {
public:
    CapsuleBuilder(const PlantBody& body, const PlantSkeletonTree& tree,
                   Array<PlantCapsule>& capsules) noexcept
        : body_(body), tree_(tree), capsules_(capsules), ends_(capsules.GetAllocator()) {
    }

    Result<void> AddBranch(uint32 branch) noexcept {
        branch_ = branch;
        points_ = body_.skeleton.PointsOf(body_.skeleton.branches[branch]);
        const auto last = static_cast<uint32>(points_.Size() - 1);
        uint32 first = 0;
        auto done = Result<void>::Success();
        for (const uint32 child : tree_.Children(branch)) {
            const uint32 fork = tree_.AttachIndex(child);
            if (done && fork > first) {
                done = AddSpan(first, fork);
                first = fork;
            }
        }

        return done && last > first ? AddSpan(first, last) : Move(done);
    }

private:
    const Vec3& PositionAt(uint32 at) const noexcept {
        return body_.skeleton.points[points_[at]].position;
    }

    // 줄기가 아닌 가지의 첫 점에는 부모의 굵기가 적혀 있다.
    float RadiusAt(uint32 at) const noexcept {
        return at == 0 ? body_.baseRadii[branch_] : body_.skeleton.points[points_[at]].radius;
    }

    // [first, last]를 충분히 곧은 구간들로 나눠 더한다.
    Result<void> AddSpan(uint32 first, uint32 last) noexcept {
        ends_.Clear();
        auto done = ends_.TryPushBack(last);
        while (done && !ends_.IsEmpty()) {
            const uint32 end = ends_.Last();
            const uint32 middle = FindBend(first, end);
            if (middle != first) {
                done = ends_.TryPushBack(middle);
                continue;
            }

            done = AddCapsule(first, end);
            first = end;
            (void)ends_.TryPopBack();
        }

        return done;
    }

    // 축에서 가장 많이 벗어난 점이다. 모두 가까우면 first다.
    uint32 FindBend(uint32 first, uint32 last) const noexcept {
        uint32 found = first;
        float most = 0.0f;
        for (uint32 at = first + 1; at < last; ++at) {
            const float away = DistanceToAxis(PositionAt(at), PositionAt(first), PositionAt(last));
            if (away > 0.5f * RadiusAt(at) && away > most) {
                found = at;
                most = away;
            }
        }

        return found;
    }

    static float DistanceToAxis(const Vec3& point, const Vec3& start, const Vec3& end) noexcept {
        const Vec3 axis = end - start;
        const float square = Dot(axis, axis);
        const float along =
            square > 0.0f ? math::Clamp(Dot(point - start, axis) / square, 0.0f, 1.0f) : 0.0f;
        return Distance(point, start + axis * along);
    }

    Result<void> AddCapsule(uint32 first, uint32 last) noexcept {
        PlantCapsule capsule;
        capsule.start = PositionAt(first);
        capsule.end = PositionAt(last);
        capsule.radius = 0.5f * (RadiusAt(first) + RadiusAt(last));
        capsule.branch = branch_;
        capsule.pointInBranch = first;
        return capsule.start == capsule.end || capsule.radius < PlantCapsule::MinRadius
                   ? Result<void>::Success()
                   : capsules_.TryPushBack(capsule);
    }

    const PlantBody& body_;
    const PlantSkeletonTree& tree_;
    Array<PlantCapsule>& capsules_;
    // 아직 만들지 않은 구간들의 끝이다. 마지막 것이 밑동에 가장 가깝다.
    Array<uint32> ends_;
    Span<const uint32> points_;
    uint32 branch_ = 0;
};

} // namespace

Result<void> BuildPlantCapsules(PlantCollisionMode mode, const PlantBody& body,
                                const PlantSkeletonTree& tree,
                                Array<PlantCapsule>& capsules) noexcept {
    Array<PlantCapsule> built(capsules.GetAllocator());
    CapsuleBuilder builder(body, tree, built);
    for (uint32 branch = 0; branch < body.skeleton.branches.Size(); ++branch) {
        const bool isWanted =
            mode == PlantCollisionMode::AllGenerations ||
            (mode == PlantCollisionMode::TrunkOnly && body.skeleton.branches[branch].IsTrunk());
        if (!isWanted) {
            continue;
        }

        if (auto added = builder.AddBranch(branch); !added) {
            return added;
        }
    }

    capsules = Move(built);
    return Result<void>::Success();
}

} // namespace rocks::plant
