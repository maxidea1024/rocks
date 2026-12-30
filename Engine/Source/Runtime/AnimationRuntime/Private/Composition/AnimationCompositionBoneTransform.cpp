#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionBoneScratch.h>
#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

#include <Base/InitializerList.h>

// 한 순간의 본 변환이다(Docs/Design/AnimationComposition 8.7절).
namespace rocks {

namespace animation_composition_bone_transform {

Result<void> SizeBuffers(usize boneCount, AnimationCompositionBoneScratch& scratch) noexcept {
    for (Array<Transform3f>* buffer :
         {&scratch.local, &scratch.component, &scratch.additive, &scratch.baseLocal}) {
        if (auto sized = buffer->TryResize(boneCount); !sized) {
            return sized;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_composition_bone_transform

Result<Transform3f> ExtractAnimationCompositionBoneTransform(
    const PoseSkeleton& skeleton, const AnimationCompositionData& composition,
    const AnimationCompositionBinding& binding, float position, bool atSectionEnd, uint32 bone,
    AnimationCompositionBoneScratch& scratch) noexcept {
    if (bone >= skeleton.BoneCount() || !math::IsFinite(position)) {
        return Result<Transform3f>::Failure(ErrorCode::InvalidArgument);
    }

    // root motion처럼 첫 트랙만 본다.
    const Optional<AnimationCompositionClipPosition> found =
        composition.tracks.IsEmpty()
            ? Optional<AnimationCompositionClipPosition>()
            : FindAnimationCompositionClip(composition.tracks[0], position, atSectionEnd);
    if (!found) {
        return Result<Transform3f>::Success(skeleton.ReferenceComponent()[bone]);
    }

    const AnimationCompositionTrack& track = composition.tracks[0];
    const uint32 clip = track.segments[found->segment].clip;
    ROCKS_ASSERT(binding.clips.Size() == composition.clips.Size());
    ROCKS_ASSERT(binding.clips[clip].BoneCount() == skeleton.BoneCount());

    RequiredBones required(scratch.local.GetAllocator());
    const uint16 bones[] = {static_cast<uint16>(bone)};
    if (auto built = BuildBoneChains(skeleton, bones, required); !built) {
        return Result<Transform3f>::Failure(built.Error());
    }

    if (auto sized =
            animation_composition_bone_transform::SizeBuffers(skeleton.BoneCount(), scratch);
        !sized) {
        return Result<Transform3f>::Failure(sized.Error());
    }

    // 쓰는 범위의 끝은 클립 길이를 허용 오차만큼 넘을 수 있다.
    const double seconds =
        math::Min(found->seconds, static_cast<double>(composition.clips[clip].data->playLength));
    const bool isAdditive = track.additiveType != AdditiveType::None;
    // 움직임을 뽑지 않은 자세를 주므로 root를 고정하지 않는다.
    constexpr bool ExtractsRootMotion = false;
    EvaluateSharedAnimationClip(skeleton, required, composition.clips.View(), binding.clips.View(),
                                clip, seconds, ExtractsRootMotion,
                                isAdditive ? scratch.additive.View() : scratch.local.View(),
                                scratch.component.View(), scratch.baseLocal.View());
    if (isAdditive) {
        constexpr float FullWeight = 1.0f;
        ResetToReferencePose(skeleton, required.Evaluate(), scratch.local.View());
        AccumulateAdditive(skeleton, scratch.local.View(), scratch.additive.View(), FullWeight,
                           track.additiveType, required.Evaluate());
    }

    FillComponentSpace(skeleton, scratch.local.View(), required.Component(),
                       scratch.component.View());
    return Result<Transform3f>::Success(scratch.component[bone]);
}

} // namespace rocks
