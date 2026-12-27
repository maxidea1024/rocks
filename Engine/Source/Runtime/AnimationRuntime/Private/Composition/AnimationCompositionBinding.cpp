#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>

namespace rocks {

Result<void> BuildAnimationCompositionBinding(
    const PoseSkeleton& bones, const AnimationCompositionData& composition,
    AnimationCompositionBinding& out, Array<SharedAnimationClipWarning>& warnings) noexcept {
    return BindSharedAnimationClips(bones, composition.clips.View(), out.clips, warnings);
}

AdditiveClipInput AnimationCompositionAdditiveInput(const AnimationCompositionData& composition,
                                                    const AnimationCompositionBinding& binding,
                                                    uint32 clip) noexcept {
    return SharedAnimationClipAdditiveInput(composition.clips.View(), binding.clips.View(), clip);
}

} // namespace rocks
