#include "../PoseMath.h"
#include "AnimationAttributeSetAccess.h"
#include "AnimationAttributeUnion.h"
#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>

namespace rocks {

AnimationAttributeBlender::AnimationAttributeBlender(Allocator& allocator) noexcept
    : entries_(allocator) {
}

double AnimationAttributeBlender::CountedWeight(float weight) noexcept {
    return animation_runtime_detail::IsRelevantWeight(weight) ? static_cast<double>(weight) : 0.0;
}

Result<void> AnimationAttributeBlender::TryMergeKeys(const AnimationAttributeSet& source) noexcept {
    return animation_runtime_detail::UniteWithAnimationAttributes(
        entries_, source.Values(), [](Entry&, bool, const AnimationAttribute*) noexcept {});
}

Result<void> AnimationAttributeBlender::TryStart(AnimationAttributeSet& out) const noexcept {
    Array<AnimationAttribute>& values =
        animation_runtime_detail::AnimationAttributeSetAccess::Values(out);
    if (auto reserved = values.TryEnsureCapacity(entries_.Size()); !reserved) {
        return reserved;
    }

    values.Clear();
    return Result<void>::Success();
}

void AnimationAttributeBlender::Append(const Entry& entry, double total,
                                       AnimationAttributeSet& out) noexcept {
    AnimationAttribute attribute;
    attribute.key = entry.key;
    attribute.mode = entry.blended.Mode();
    attribute.value = entry.blended.Finish(total);
    // TryStart가 자리를 잡았으므로 실패하지 않는다.
    (void)animation_runtime_detail::AnimationAttributeSetAccess::Values(out).TryPushBack(
        Move(attribute));
}

} // namespace rocks
