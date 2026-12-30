#pragma once

#include <AnimationRuntime/PerBoneBlendScratch.h>

namespace rocks::animation_runtime_detail {

// PerBoneBlendScratch 버퍼를 모듈 안에서 꺼낸다(BlendPosesPerBoneFilter가 쓴다).
struct PerBoneBlendScratchAccess {
    static Array<Quat>& SourceRotations(PerBoneBlendScratch& scratch) noexcept {
        return scratch.sourceRotations_;
    }

    static Array<Quat>& TargetRotations(PerBoneBlendScratch& scratch) noexcept {
        return scratch.targetRotations_;
    }

    static Array<Quat>& BlendRotations(PerBoneBlendScratch& scratch) noexcept {
        return scratch.blendRotations_;
    }

    static Array<Vec3>& SourceScales(PerBoneBlendScratch& scratch) noexcept {
        return scratch.sourceScales_;
    }

    static Array<Vec3>& TargetScales(PerBoneBlendScratch& scratch) noexcept {
        return scratch.targetScales_;
    }

    static Array<Vec3>& BlendScales(PerBoneBlendScratch& scratch) noexcept {
        return scratch.blendScales_;
    }
};

} // namespace rocks::animation_runtime_detail
