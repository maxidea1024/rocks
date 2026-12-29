#include <AnimationRuntime/Attributes/AnimationAttributeSearch.h>

#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <AnimationRuntime/PoseSkeleton.h>

namespace rocks {

const AnimationAttributeValue* FindAnimationAttribute(const AnimationAttributeSet& attributes,
                                                      const PoseSkeleton& bones,
                                                      const AnimationAttributeKey& key,
                                                      AnimationAttributeLookup lookup) noexcept {
    if (attributes.IsEmpty() || key.bone >= bones.BoneCount()) {
        return nullptr;
    }

    AnimationAttributeKey searched = key;
    while (true) {
        if (const AnimationAttributeValue* const found = attributes.Find(searched)) {
            return found;
        }

        const int32 parent = bones.ParentIndex(searched.bone);
        const bool isDone =
            lookup == AnimationAttributeLookup::BoneOnly ||
            (lookup == AnimationAttributeLookup::ImmediateParent && searched.bone != key.bone);
        if (parent < 0 || isDone) {
            return nullptr;
        }

        searched.bone = static_cast<uint16>(parent);
    }
}

} // namespace rocks
