#include "ReferenceAdditive.h"

#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <PoseRetarget/RetargetInput.h>
#include <PoseRetargetTools/ClipRetargetInput.h>
#include <PoseRetargetTools/ClipRetargetRig.h>

namespace rocks::clip_retarget {

namespace {

// tracks와 짝이 같고 값은 원본 뼈대의 기준 local인, 키가 하나인 재생 데이터다.
Result<void> BuildReferencePlayback(const PoseSkeleton& bones, const ClipBinding& binding,
                                    const ClipPlayback& playback, ClipPlayback& out) noexcept {
    out.sampleRate = playback.sampleRate;
    out.sampleCount = 1;
    for (uint32 index = 0; index < binding.TrackCount(); ++index) {
        const int32 bone = binding.Track(index).bone;
        const Transform3f reference =
            bone >= 0 ? bones.SkeletonReferenceLocal()[static_cast<uint32>(bone)]
                      : Transform3f::Identity();
        ClipPlaybackTrack track(out.tracks.GetAllocator());
        auto step = track.translation.TryPushBack(reference.translation);
        if (step) {
            step = track.rotation.TryPushBack(reference.rotation);
        }

        if (step) {
            step = track.scale.TryPushBack(reference.scale);
        }

        if (step) {
            step = out.tracks.TryPushBack(Move(track));
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

} // namespace

ReferenceAdditive::ReferenceAdditive(const ClipRetargetInput& input, Allocator& allocator) noexcept
    : input_(&input), type_(input.additiveType), runner_(allocator), source_(allocator),
      neutral_(allocator), bones_(allocator) {
}

bool ReferenceAdditive::IsNeeded(const ClipRetargetInput& input) noexcept {
    return input.additiveType != AdditiveType::None &&
           input.additiveBasePose == AdditiveBasePose::RefPose;
}

Result<void> ReferenceAdditive::Prepare() noexcept {
    const PoseSkeleton& target = input_->rig->Target();
    auto step = FillSource(source_.GetAllocator());
    if (step) {
        step = runner_.Bind(input_->rig->Binding());
    }

    if (step) {
        step = neutral_.TryResize(target.BoneCount());
    }

    for (uint32 bone = 0; step && bone < target.RawBoneCount(); ++bone) {
        step = bones_.TryPushBack(static_cast<uint16>(bone));
    }

    return step;
}

Result<void> ReferenceAdditive::FillSource(Allocator& allocator) noexcept {
    const ClipRetargetRig& rig = *input_->rig;
    ClipPlayback reference(allocator);
    Pose pose(allocator);
    auto step =
        BuildReferencePlayback(rig.Source(), *input_->binding, *input_->playback, reference);
    if (step) {
        step = pose.Reset(rig.Source());
    }

    if (step) {
        step = source_.TryResize(rig.Source().BoneCount());
    }

    if (!step) {
        return step;
    }

    EvaluateClipPose(rig.Source(), *input_->binding, reference, rig.SourceBones(),
                     ClipPoseContext{}, pose.Local(), source_.View());
    FillComponentSpace(rig.Source(), pose.Local(), rig.SourceBones().Component(), source_.View());
    return Result<void>::Success();
}

void ReferenceAdditive::Apply(const RetargetInput& frame, Span<Transform3f> local) noexcept {
    const PoseSkeleton& target = input_->rig->Target();
    RetargetInput still = frame;
    still.source = source_.View();
    // 까닭은 진짜 pose를 옮길 때 알렸다.
    (void)runner_.Run(still, neutral_.View());
    if (type_ == AdditiveType::MeshSpaceRotation) {
        ConvertToMeshRotation(target, local, bones_.View());
        ConvertToMeshRotation(target, neutral_.View(), bones_.View());
    }

    ConvertToAdditive(local, neutral_.View(), bones_.View());
    // neutral_의 자리에 대상 뼈대의 기준을 놓고 차이를 얹는다.
    for (const uint16 bone : bones_) {
        neutral_[bone] = target.SkeletonReferenceLocal()[bone];
    }

    constexpr float FullWeight = 1.0f;
    AccumulateAdditive(target, neutral_.View(), local, FullWeight, type_, bones_.View());
    for (const uint16 bone : bones_) {
        local[bone] = neutral_[bone];
    }
}

} // namespace rocks::clip_retarget
