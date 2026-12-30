#include "AnimationAttributeSetAccess.h"
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <Core/Algorithms.h>

namespace rocks {

AnimationAttributeBlendModeTable::AnimationAttributeBlendModeTable(Allocator& allocator) noexcept
    : entries_(allocator) {
}

usize AnimationAttributeBlendModeTable::LowerBound(Name name) const noexcept {
    return algo::LowerBound(entries_.View(), name,
                            [](const Entry& entry, const Name& wanted) noexcept {
                                return animation_runtime_detail::CurveNameLess(entry.name, wanted);
                            });
}

Result<void> AnimationAttributeBlendModeTable::TrySet(Name name,
                                                      AnimationAttributeBlendMode mode) noexcept {
    const usize index = LowerBound(name);
    if (index < entries_.Size() && entries_[index].name == name) {
        entries_[index].mode = mode;
        return Result<void>::Success();
    }

    Entry entry;
    entry.name = name;
    entry.mode = mode;
    return entries_.TryInsert(entry, index);
}

AnimationAttributeBlendMode AnimationAttributeBlendModeTable::ModeOf(Name name) const noexcept {
    const usize index = LowerBound(name);
    return index < entries_.Size() && entries_[index].name == name ? entries_[index].mode
                                                                   : default_;
}

void AnimationAttributeBlendModeTable::ApplyTo(AnimationAttributeSet& attributes) const noexcept {
    for (AnimationAttribute& attribute :
         animation_runtime_detail::AnimationAttributeSetAccess::Values(attributes)) {
        attribute.mode = ModeOf(attribute.key.name);
    }
}

} // namespace rocks
