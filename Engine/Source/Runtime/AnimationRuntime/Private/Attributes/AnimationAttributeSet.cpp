#include "AnimationAttributeSetAccess.h"
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>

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

Result<void> AnimationAttributeSet::TryAssign(const AnimationAttributeSet& other,
                                              const RequiredBones& bones) noexcept {
    ROCKS_ASSERT(this != &other);
    if (auto reserved = values_.TryEnsureCapacity(other.values_.Size()); !reserved) {
        return reserved;
    }

    values_.Clear();
    for (const AnimationAttribute& attribute : other.values_) {
        if (bones.Contains(attribute.key.bone)) {
            // 자리를 미리 잡았으므로 실패하지 않는다.
            (void)values_.TryPushBack(attribute);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
