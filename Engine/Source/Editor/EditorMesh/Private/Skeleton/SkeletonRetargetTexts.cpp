#include "SkeletonRetargetTexts.h"

#include <Animation/Skeleton.generated.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

Result<Text> RetargetModeName(BoneTranslationRetarget mode) noexcept {
    // 값이 0부터 이어져 색인과 같다.
    return EnumeratorDisplayName(GeneratedType<BoneTranslationRetarget>::Schema(),
                                 static_cast<uint32>(mode));
}

TextLiteral RetargetModeToolTip(BoneTranslationRetarget mode) noexcept {
    switch (mode) {
    case BoneTranslationRetarget::Animation:
        break;
    case BoneTranslationRetarget::Skeleton:
        return Loc("SkeletonTree.Retarget.SkeletonToolTip", "Use translation from Skeleton.");
    case BoneTranslationRetarget::AnimationScaled:
        return Loc("SkeletonTree.Retarget.AnimationScaledToolTip",
                   "Use translation from animation, scale length by Skeleton's proportions.");
    case BoneTranslationRetarget::AnimationRelative:
        return Loc("SkeletonTree.Retarget.AnimationRelativeToolTip",
                   "Use relative translation from animation similar to an additive animation.");
    case BoneTranslationRetarget::OrientAndScale:
        return Loc("SkeletonTree.Retarget.OrientAndScaleToolTip", "Orient And Scale Translation.");
    }

    return Loc("SkeletonTree.Retarget.AnimationToolTip", "Use translation from animation.");
}

TextLiteral RecursiveRetargetText(BoneTranslationRetarget mode) noexcept {
    switch (mode) {
    case BoneTranslationRetarget::Animation:
        break;
    case BoneTranslationRetarget::Skeleton:
        return Loc("SkeletonTree.Retarget.RecursiveSkeleton",
                   "Recursively Set Translation Retargeting Skeleton");
    case BoneTranslationRetarget::AnimationScaled:
        return Loc("SkeletonTree.Retarget.RecursiveAnimationScaled",
                   "Recursively Set Translation Retargeting AnimationScaled");
    case BoneTranslationRetarget::AnimationRelative:
        return Loc("SkeletonTree.Retarget.RecursiveAnimationRelative",
                   "Recursively Set Translation Retargeting AnimationRelative");
    case BoneTranslationRetarget::OrientAndScale:
        return Loc("SkeletonTree.Retarget.RecursiveOrientAndScale",
                   "Recursively Set Translation Retargeting OrientAndScale");
    }

    return Loc("SkeletonTree.Retarget.RecursiveAnimation",
               "Recursively Set Translation Retargeting Animation");
}

} // namespace rocks::editor
