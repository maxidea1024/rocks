#include "AnimationAttributeSetAccess.h"
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <Core/Algorithms.h>

namespace rocks {

namespace {

// key 이상인 첫 칸이다.
usize AnimationAttributeLowerBound(Span<const AnimationAttribute> values,
                                   const AnimationAttributeKey& key) noexcept {
    return algo::LowerBound(
        values, key,
        [](const AnimationAttribute& attribute, const AnimationAttributeKey& wanted) noexcept {
            return animation_runtime_detail::AnimationAttributeKeyLess(attribute.key, wanted);
        });
}

} // namespace

AnimationAttributeSet::AnimationAttributeSet(Allocator& allocator) noexcept : values_(allocator) {
}

const AnimationAttributeValue*
AnimationAttributeSet::Find(const AnimationAttributeKey& key) const noexcept {
    const usize index = AnimationAttributeLowerBound(values_.View(), key);
    return index < values_.Size() && values_[index].key == key ? &values_[index].value : nullptr;
}

Result<void> AnimationAttributeSet::TrySet(uint16 bone, Name name,
                                           const AnimationAttributeValue& value,
                                           AnimationAttributeBlendMode mode) noexcept {
    AnimationAttribute attribute;
    attribute.key = {bone, name, AnimationAttributeTypeOf(value)};
    attribute.mode = mode;
    attribute.value = value;
    const usize index = AnimationAttributeLowerBound(values_.View(), attribute.key);
    if (index < values_.Size() && values_[index].key == attribute.key) {
        values_[index] = Move(attribute);
        return Result<void>::Success();
    }

    return values_.TryInsert(Move(attribute), index);
}

void AnimationAttributeSet::Remove(const AnimationAttributeKey& key) noexcept {
    const usize index = AnimationAttributeLowerBound(values_.View(), key);
    if (index < values_.Size() && values_[index].key == key) {
        (void)values_.TryRemoveAt(index);
    }
}

Result<void> AnimationAttributeSet::TryAssign(const AnimationAttributeSet& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    if (auto reserved = values_.TryEnsureCapacity(other.values_.Size()); !reserved) {
        return reserved;
    }

    values_.Clear();
    return values_.TryAppend(other.values_.View());
}

} // namespace rocks
