#include "AnimationClipFacts.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<void> ReadAnimationClipFacts(EditorPackageSet& packages, ObjectHandle clip,
                                    AnimationClipFacts& out) noexcept {
    return ReadObject<AnimationClip>(packages.Registry(), packages.Access(), clip,
                                     [&](const AnimationClip& value) noexcept {
                                         out.length = AnimationClipLength(value);
                                         out.rateScale = value.rateScale;
                                         out.additiveType = value.additive.type;
                                         out.frameRate = value.source.frameRate;
                                         out.skeleton = value.skeleton.Handle();
                                         out.baseClip = AnimationClipBaseClip(value);
                                         return Result<void>::Success();
                                     });
}

AnimationClipProblem FindAnimationClipProblem(EditorPackageSet& packages,
                                              const AnimationClipFacts& facts,
                                              ObjectHandle skeleton) noexcept {
    if (skeleton.IsNull() || facts.skeleton != skeleton) {
        return AnimationClipProblem::OtherSkeleton;
    }

    if (!facts.baseClip.IsNull()) {
        AnimationClipFacts base;
        if (!ReadAnimationClipFacts(packages, facts.baseClip, base) || base.skeleton != skeleton) {
            return AnimationClipProblem::BaseClip;
        }
    }

    return math::IsFinite(facts.rateScale) && facts.rateScale != 0.0f ? AnimationClipProblem::None
                                                                      : AnimationClipProblem::Rate;
}

} // namespace rocks::editor
