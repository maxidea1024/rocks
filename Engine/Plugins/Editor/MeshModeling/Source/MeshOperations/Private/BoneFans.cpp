#include "BoneFans.h"

#include <Base/NumericLimits.h>
#include <Core/Math/IntersectionDistance.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

Result<void> BoneFans::Build(Span<const MeshBindBone> bones) noexcept {
    if (bones.IsEmpty() || bones.Size() > NumericLimits<uint16>::Max()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = positions_.TryResize(bones.Size()); !sized) {
        return sized;
    }

    if (auto sized = begins_.TryResize(bones.Size() + 1); !sized) {
        return sized;
    }

    for (uint32& begin : begins_) {
        begin = 0;
    }

    usize linked = 0;
    for (usize bone = 0; bone < bones.Size(); ++bone) {
        const int32 parent = bones[bone].parent;
        if (!bones[bone].position.IsFinite() ||
            (parent >= 0 && static_cast<usize>(parent) >= bone)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        positions_[bone] = bones[bone].position;
        if (parent >= 0) {
            ++begins_[static_cast<usize>(parent) + 1];
            ++linked;
        }
    }

    for (usize bone = 0; bone < bones.Size(); ++bone) {
        begins_[bone + 1] += begins_[bone];
    }

    if (auto sized = ends_.TryResize(linked); !sized) {
        return sized;
    }

    // 채우는 동안 begins_[부모]를 다음 자리로 쓰고, 끝나면 한 칸씩 되돌린다.
    for (const MeshBindBone& bone : bones) {
        if (bone.parent >= 0) {
            ends_[begins_[static_cast<usize>(bone.parent)]++] = bone.position;
        }
    }

    for (usize bone = bones.Size(); bone > 0; --bone) {
        begins_[bone] = begins_[bone - 1];
    }

    begins_[0] = 0;
    return Result<void>::Success();
}

Span<const Vec3d> BoneFans::Ends(uint32 bone) const noexcept {
    return IsEnd(bone)
               ? Span<const Vec3d>(&positions_[bone], 1)
               : Span<const Vec3d>(ends_.Data() + begins_[bone], begins_[bone + 1] - begins_[bone]);
}

double BoneFans::Distance(uint32 bone, const Vec3d& point) const noexcept {
    double nearest = NumericLimits<double>::Max();
    for (const Vec3d& end : Ends(bone)) {
        const auto squared = TryDistanceSquared(Segment<double>(positions_[bone], end), point);
        nearest = squared ? math::Min(nearest, squared.Value()) : nearest;
    }

    return math::Sqrt(nearest);
}

} // namespace rocks
