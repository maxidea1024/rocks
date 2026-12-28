#include "SkeletalMeshShownPose.h"

#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>

namespace rocks {

SkeletalMeshShownPose::SkeletalMeshShownPose(Allocator& allocator) noexcept
    : local_(allocator), curves_(allocator) {
}

Result<void> SkeletalMeshShownPose::Keep(Span<const Transform3f> local,
                                         const CurveSet& curves) noexcept {
    if (isBehind_) {
        return Result<void>::Success();
    }

    if (auto sized = local_.TryResize(local.Size()); !sized) {
        return sized;
    }

    if (auto copied = OverrideCurves(curves_, curves); !copied) {
        return copied;
    }

    for (usize bone = 0; bone < local.Size(); ++bone) {
        local_[bone] = local[bone];
    }

    isBehind_ = true;
    return Result<void>::Success();
}

Result<void> SkeletalMeshShownPose::MoveToward(const RequiredBones& required,
                                               Span<const Transform3f> local,
                                               const CurveSet& curves, float blend) noexcept {
    ROCKS_ASSERT(isBehind_ && local.Size() == local_.Size());
    if (blend >= 1.0f) {
        isBehind_ = false;
        return Result<void>::Success();
    }

    if (auto moved = LerpCurvesTo(curves_, curves, blend); !moved) {
        isBehind_ = false;
        return moved;
    }

    BlendTwoPoses(local_.View(), local, 1.0f - blend, required.Evaluate(), local_.View());
    return Result<void>::Success();
}

} // namespace rocks
