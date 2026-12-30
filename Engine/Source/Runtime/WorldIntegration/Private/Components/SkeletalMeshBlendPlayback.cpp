#include "SkeletalMeshBlendPlayback.h"

#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <AnimationRuntime/Blend/AnimationBlendExtraction.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

Result<void>
SkeletalMeshBlendPlayback::SetData(SharedPtr<const AnimationBlendShared> data) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data));
    if (auto reserved = advanced_.TryReserve(data->samples.Size()); !reserved) {
        return reserved;
    }

    if (auto ready = player_.Initialize(*data); !ready) {
        return ready;
    }

    bindings_.Clear();
    advanced_.Clear();
    data_ = Move(data);
    return Result<void>::Success();
}

void SkeletalMeshBlendPlayback::Release() noexcept {
    bindings_.Clear();
    advanced_.Clear();
    data_.Reset();
}

void SkeletalMeshBlendPlayback::Restart(Vec2 input, double position, bool loop) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    input_ = input;
    player_.Reset();
    player_.SetPosition(*data_, position);
    Step(0.0, 0.0f, loop);
    hasAdvanced_ = false;
}

void SkeletalMeshBlendPlayback::SetInput(Vec2 input, bool loop) noexcept {
    if (hasAdvanced_) {
        input_ = input;
    } else {
        Restart(input, player_.Position(), loop);
    }
}

void SkeletalMeshBlendPlayback::Advance(double deltaSeconds, float playRate, bool loop) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    Step(deltaSeconds, playRate, loop);
    hasAdvanced_ = hasAdvanced_ || deltaSeconds > 0.0;
    advanced_.Clear();
    // SetData가 자리를 잡아 실패하지 않는다.
    (void)advanced_.TryAppend(player_.Samples());
}

void SkeletalMeshBlendPlayback::Step(double deltaSeconds, float playRate, bool loop) noexcept {
    AnimationBlendStep step;
    step.input = Vec2d(input_.x, input_.y);
    step.deltaSeconds = deltaSeconds;
    step.playRate = playRate;
    step.loop = loop;
    player_.Advance(*data_, step);
}

void SkeletalMeshBlendPlayback::SetPosition(double position) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    player_.SetPosition(*data_, position);
}

Vec2 SkeletalMeshBlendPlayback::SmoothedInput() const noexcept {
    const Vec2d smoothed = player_.SmoothedInput();
    return Vec2(static_cast<float>(smoothed.x), static_cast<float>(smoothed.y));
}

double SkeletalMeshBlendPlayback::Length() const noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    return player_.Length(*data_);
}

bool SkeletalMeshBlendPlayback::IsAdditive() const noexcept {
    return data_ && data_->additiveType != AdditiveType::None;
}

Result<void> SkeletalMeshBlendPlayback::Bind(const PoseSkeleton& bones,
                                             Array<SharedAnimationClipWarning>& warnings) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    const usize differenceSize = IsAdditive() ? bones.BoneCount() : 0;
    if (auto sized = difference_.TryResize(differenceSize); !sized) {
        return sized;
    }

    if (auto prepared = scratch_.Prepare(*data_, bones); !prepared) {
        return prepared;
    }

    return BindSharedAnimationClips(bones, data_->clips.View(), bindings_, warnings);
}

uint32 SkeletalMeshBlendPlayback::CurveCapacity() const noexcept {
    usize count = 0;
    if (data_) {
        for (const SharedAnimationClip& clip : data_->clips) {
            count += clip.data->playback.curves.Size();
        }
    }

    return static_cast<uint32>(count);
}

void SkeletalMeshBlendPlayback::EvaluatePose(const PoseSkeleton& bones,
                                             const RequiredBones& required, bool extractRootMotion,
                                             Span<Transform3f> local) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    if (!IsAdditive()) {
        EvaluateAnimationBlend(bones, required, *data_, bindings_.View(), player_,
                               extractRootMotion, local, scratch_);
        return;
    }

    const Span<const Transform3f> reference = bones.ReferenceLocal();
    for (const uint16 bone : required.Evaluate()) {
        local[bone] = reference[bone];
    }

    AddPose(bones, required, extractRootMotion, local);
}

void SkeletalMeshBlendPlayback::AddPose(const PoseSkeleton& bones, const RequiredBones& required,
                                        bool extractRootMotion, Span<Transform3f> local) noexcept {
    ROCKS_ASSERT(IsAdditive());
    EvaluateAnimationBlend(bones, required, *data_, bindings_.View(), player_, extractRootMotion,
                           difference_.View(), scratch_);
    constexpr float FullWeight = 1.0f;
    AccumulateAdditive(bones, local, difference_.View(), FullWeight, data_->additiveType,
                       required.Evaluate());
}

Result<void> SkeletalMeshBlendPlayback::EvaluateCurves(CurveSet& out) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    return EvaluateAnimationBlendCurves(*data_, bindings_.View(), player_, out, scratch_);
}

Result<void>
SkeletalMeshBlendPlayback::EvaluateAttributes(const RequiredBones& required,
                                              const AnimationAttributeBlendModeTable* modes,
                                              AnimationAttributeSet& out) noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    return EvaluateAnimationBlendAttributes(required, *data_, bindings_.View(), player_, modes, out,
                                            scratch_);
}

Optional<Transform3f> SkeletalMeshBlendPlayback::RootMotion() const noexcept {
    ROCKS_ASSERT(static_cast<bool>(data_));
    return ExtractAnimationBlendRootMotion(*data_, bindings_.View(), advanced_.View());
}

} // namespace rocks
