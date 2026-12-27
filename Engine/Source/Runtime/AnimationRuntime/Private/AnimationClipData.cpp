#include <AnimationRuntime/AnimationClipData.h>
#include <Core/Move.h>

namespace rocks {

Result<void> ReadAnimationClipData(const AnimationClip& clip, const Skeleton& skeleton,
                                   const Package& package, AnimationClipData& out,
                                   ClipDiagnostic* failure) noexcept {
    if (auto validated =
            ValidateCookedAnimationClip(clip, package, skeleton, out.playback, failure);
        !validated) {
        return validated;
    }

    if (auto copied = CopyClipEvents(clip.events.View(), out.events); !copied) {
        return copied;
    }

    out.hasEventSettings = HasClipEventSettings(out.events.View());

    if (auto copied = out.syncMarkers.TryAppend(clip.syncMarkers.View()); !copied) {
        return copied;
    }

    if (auto copied = out.skeletonReference.TryAppend(skeleton.bones.referencePose.View());
        !copied) {
        return copied;
    }

    // 클립 retargetSource 이름의 pose만 둔다(binding이 이름으로 찾는다 — 없으면 binding 경고).
    if (!clip.retargetSource.IsNone()) {
        for (const NamedReferencePose& named : skeleton.retargetSources) {
            if (named.name != clip.retargetSource) {
                continue;
            }

            NamedReferencePose copy(out.retargetSources.GetAllocator());
            copy.name = named.name;
            if (auto copied = copy.pose.TryAppend(named.pose.View()); !copied) {
                return copied;
            }

            if (auto pushed = out.retargetSources.TryPushBack(Move(copy)); !pushed) {
                return pushed;
            }

            break;
        }
    }

    out.playLength = static_cast<float>(out.playback.Length());
    out.rateScale = clip.rateScale;
    out.interpolation = clip.interpolation;
    out.rootMotion = clip.rootMotion;
    out.additiveType = clip.additive.type;
    out.additiveBasePose = clip.additive.basePose;
    out.additiveBasePoseFrame = clip.additive.basePoseFrame;
    out.skeleton = skeleton.Id();
    out.retargetSource = clip.retargetSource;
    return Result<void>::Success();
}

} // namespace rocks
