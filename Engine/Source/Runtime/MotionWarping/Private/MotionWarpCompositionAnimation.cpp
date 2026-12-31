#include <AnimationRuntime/ClipPoseContext.h>
#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/RootMotion.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpCompositionAnimation.h>

// 컴포지션 재생에서 계산에 드는 값을 읽는다(Docs/Design/MotionWarping 4.2절).
namespace rocks {

namespace motion_warp_composition_animation {

// 구간의 끝에서 읽으므로 두 세그먼트나 두 반복이 만나는 시간에는 앞의 것을 본다.
constexpr bool AtSectionEnd = true;

// 첫 트랙의 클립 하나와 그 시간이다.
struct ClipMoment {
    const AnimationClipData* clip = nullptr;
    uint32 index = 0;
    double seconds = 0.0;
};

ClipMoment FindClip(const AnimationCompositionData& composition, float time) noexcept {
    ClipMoment moment;
    if (composition.tracks.IsEmpty()) {
        return moment;
    }

    const AnimationCompositionTrack& track = composition.tracks[0];
    if (const auto found = FindAnimationCompositionClip(track, time, AtSectionEnd)) {
        moment.index = track.segments[found->segment].clip;
        moment.clip = composition.clips[moment.index].data.Get();
        // 쓰는 범위의 끝은 클립 길이를 허용 오차만큼 넘을 수 있다.
        moment.seconds = math::Min(found->seconds, static_cast<double>(moment.clip->playLength));
    }

    return moment;
}

} // namespace motion_warp_composition_animation

MotionWarpCompositionAnimation::MotionWarpCompositionAnimation(
    const PoseSkeleton& skeleton, const AnimationCompositionData& composition,
    const AnimationCompositionBinding& binding, float motionEnd,
    AnimationCompositionBoneScratch& scratch) noexcept
    : skeleton_(skeleton), composition_(composition), binding_(binding), motionEnd_(motionEnd),
      scratch_(scratch) {
}

Transform3f MotionWarpCompositionAnimation::ExtractMotion(float begin, float end) const noexcept {
    AnimationCompositionRange range;
    range.begin = begin;
    range.end = end;
    return ExtractAnimationCompositionRootMotion(composition_, binding_,
                                                 Span<const AnimationCompositionRange>(&range, 1));
}

Transform3f MotionWarpCompositionAnimation::RootTransform(float time) const noexcept {
    const motion_warp_composition_animation::ClipMoment moment =
        motion_warp_composition_animation::FindClip(composition_, time);
    // root motion을 켜지 않은 클립에서는 메시가 root를 따라가지 않는다.
    if (moment.clip == nullptr || !moment.clip->rootMotion.enable) {
        return Transform3f::Identity();
    }

    ClipPoseContext context;
    context.interpolation = moment.clip->interpolation;
    context.rootMotion = moment.clip->rootMotion;
    const bool isAdditive = moment.clip->additiveType != AdditiveType::None;
    const AdditiveClipInput additive =
        isAdditive ? AnimationCompositionAdditiveInput(composition_, binding_, moment.index)
                   : AdditiveClipInput{};
    return ExtractRootTransform(binding_.clips[moment.index], moment.clip->playback, moment.seconds,
                                context, isAdditive ? &additive : nullptr);
}

Optional<Transform3f> MotionWarpCompositionAnimation::BoneTransform(Name bone,
                                                                    float time) const noexcept {
    const int32 index = skeleton_.FindBone(bone);
    if (index < 0) {
        return {};
    }

    const auto boneAt = [&](uint32 at) noexcept {
        return ExtractAnimationCompositionBoneTransform(
            skeleton_, composition_, binding_, time,
            motion_warp_composition_animation::AtSectionEnd, at, scratch_);
    };
    const auto found = boneAt(static_cast<uint32>(index));
    if (!found) {
        return {};
    }

    const motion_warp_composition_animation::ClipMoment moment =
        motion_warp_composition_animation::FindClip(composition_, time);
    // 자세의 root가 메시가 따라가는 변환과 다른 클립이다. root를 고정했거나, 가산이라 기준 자세의
    // root가 움직임에 들어 있지 않다.
    const bool hasOtherRoot =
        moment.clip != nullptr && moment.clip->rootMotion.enable &&
        (moment.clip->rootMotion.forceRootLock || moment.clip->additiveType != AdditiveType::None);
    if (!hasOtherRoot) {
        return found.Value();
    }

    // root에서 본 자리를 움직인 root에 다시 놓는다.
    constexpr uint32 Root = 0;
    const auto posed = boneAt(Root);
    if (!posed) {
        return {};
    }

    const Transform3f root = Transform3f::MultiplyDiscardShear(
        binding_.clips[moment.index].RootReference(), RootTransform(time));
    return Transform3f::MultiplyDiscardShear(found.Value().RelativeToDiscardShear(posed.Value()),
                                             root);
}

} // namespace rocks
