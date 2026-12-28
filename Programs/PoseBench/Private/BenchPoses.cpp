#include "BenchPoses.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks::pose_bench {

namespace {

// 본마다 이만큼까지 돌린다(라디안).
constexpr double LargestTurn = 0.3;

Quat RandomTurn(RandomStream& random) noexcept {
    const Vec3d direction(random.NextDouble01() - 0.5, random.NextDouble01() - 0.5,
                          random.NextDouble01() - 0.5);
    return Quat(Quatd::FromUnitAxisAngle(direction.NormalizedOr(Vec3d::UnitX()),
                                         random.NextDouble01() * LargestTurn));
}

} // namespace

bool BenchPoses::Fill(const BenchBody& body, RandomStream& random) noexcept {
    local_.Clear();
    component_.Clear();
    const Span<const Transform3f> reference = body.Reference();
    const Span<const int32> parents = body.Parents();
    for (uint32 pose = 0; pose < PoseCount; ++pose) {
        const usize first = component_.Size();
        for (usize bone = 0; bone < reference.Size(); ++bone) {
            Transform3f local = reference[bone];
            const int32 parent = parents[bone];
            if (parent >= 0) {
                local.rotation = RandomTurn(random) * local.rotation;
            }

            const Transform3f component =
                parent < 0 ? local
                           : Transform3f::MultiplyDiscardShear(
                                 local, component_[first + static_cast<usize>(parent)]);
            if (!local_.TryPushBack(local) || !component_.TryPushBack(component)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::pose_bench
