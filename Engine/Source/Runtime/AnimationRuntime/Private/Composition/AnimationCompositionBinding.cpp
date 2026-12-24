#include <AnimationRuntime/ClipBindingReport.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

Result<void>
BuildAnimationCompositionBinding(const PoseSkeleton& bones,
                                 const AnimationCompositionData& composition,
                                 AnimationCompositionBinding& out,
                                 Array<AnimationCompositionBindingWarning>& warnings) noexcept {
    warnings.Clear();
    Allocator& allocator = out.clips.GetAllocator();
    AnimationCompositionBinding built(allocator);
    if (auto reserved = built.clips.TryReserve(composition.clips.Size()); !reserved) {
        return reserved;
    }

    ClipBindingReport report(allocator);
    for (uint32 index = 0; index < composition.clips.Size(); ++index) {
        const AnimationClipData& clip = *composition.clips[index].data;
        ClipBinding binding(allocator);
        if (auto bound =
                BuildClipBinding(bones, clip.skeletonReference.View(), clip.retargetSources.View(),
                                 clip.playback, clip.retargetSource, binding, report);
            !bound) {
            return bound;
        }

        for (const ClipBindingWarning& warning : report.warnings) {
            if (auto pushed = warnings.TryPushBack({index, warning}); !pushed) {
                return pushed;
            }
        }

        // 자리를 이미 잡아 실패하지 않는다.
        (void)built.clips.TryPushBack(Move(binding));
    }

    out = Move(built);
    return Result<void>::Success();
}

AdditiveClipInput AnimationCompositionAdditiveInput(const AnimationCompositionData& composition,
                                                    const AnimationCompositionBinding& binding,
                                                    uint32 clip) noexcept {
    ROCKS_ASSERT(clip < composition.clips.Size());
    ROCKS_ASSERT(binding.clips.Size() == composition.clips.Size());
    const AnimationCompositionClip& value = composition.clips[clip];
    ROCKS_ASSERT(value.data->additiveType != AdditiveType::None);
    AdditiveClipInput input;
    input.type = value.data->additiveType;
    input.basePose = value.data->additiveBasePose;
    input.basePoseFrame = value.data->additiveBasePoseFrame;
    if (value.baseClip != AnimationCompositionNoClip) {
        const AnimationClipData& base = *composition.clips[value.baseClip].data;
        input.baseBinding = &binding.clips[value.baseClip];
        input.basePlayback = &base.playback;
        input.baseInterpolation = base.interpolation;
        input.baseRootMotion = base.rootMotion;
    }

    return input;
}

} // namespace rocks
