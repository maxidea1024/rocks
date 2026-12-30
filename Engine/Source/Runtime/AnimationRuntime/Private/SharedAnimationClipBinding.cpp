#include <AnimationRuntime/ClipBindingReport.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

Result<void> BindSharedAnimationClips(const PoseSkeleton& bones,
                                      Span<const SharedAnimationClip> clips,
                                      Array<ClipBinding>& out,
                                      Array<SharedAnimationClipWarning>& warnings) noexcept {
    warnings.Clear();
    Allocator& allocator = out.GetAllocator();
    Array<ClipBinding> built(allocator);
    if (auto reserved = built.TryReserve(clips.Size()); !reserved) {
        return reserved;
    }

    ClipBindingReport report(allocator);
    for (uint32 index = 0; index < clips.Size(); ++index) {
        const AnimationClipData& clip = *clips[index].data;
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
        (void)built.TryPushBack(Move(binding));
    }

    out = Move(built);
    return Result<void>::Success();
}

AdditiveClipInput SharedAnimationClipAdditiveInput(Span<const SharedAnimationClip> clips,
                                                   Span<const ClipBinding> bindings,
                                                   uint32 clip) noexcept {
    ROCKS_ASSERT(clip < clips.Size());
    ROCKS_ASSERT(bindings.Size() == clips.Size());
    const SharedAnimationClip& value = clips[clip];
    ROCKS_ASSERT(value.data->additiveType != AdditiveType::None);
    AdditiveClipInput input;
    input.type = value.data->additiveType;
    input.basePose = value.data->additiveBasePose;
    input.basePoseFrame = value.data->additiveBasePoseFrame;
    if (value.baseClip != NoSharedAnimationClip) {
        const AnimationClipData& base = *clips[value.baseClip].data;
        input.baseBinding = &bindings[value.baseClip];
        input.basePlayback = &base.playback;
        input.baseInterpolation = base.interpolation;
        input.baseRootMotion = base.rootMotion;
    }

    return input;
}

} // namespace rocks
