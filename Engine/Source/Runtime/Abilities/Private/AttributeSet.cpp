#include "AttributeTable.h"

#include <Abilities/AttributeSet.h>

namespace rocks {

AttributeSet::AttributeSet(Allocator& allocator) noexcept : members_(allocator) {
}

AttributeSet::~AttributeSet() noexcept = default;

AbilitySystemComponent* AttributeSet::AbilitySystem() const noexcept {
    return table_ != nullptr ? &table_->Component() : nullptr;
}

AttributeKey AttributeSet::KeyOf(const AttributeValue& member) const noexcept {
    for (const Member& known : members_) {
        if (known.value == &member) {
            return known.key;
        }
    }

    return {};
}

float AttributeSet::ClampBase(const AttributeKey& attribute, float value) const noexcept {
    (void)attribute;
    return value;
}

float AttributeSet::ClampCurrent(const AttributeKey& attribute, float value) const noexcept {
    (void)attribute;
    return value;
}

void AttributeSet::OnBaseChanged(const AttributeKey& attribute, float old, float now) noexcept {
    (void)attribute;
    (void)old;
    (void)now;
}

void AttributeSet::OnCurrentChanged(const AttributeKey& attribute, float old, float now) noexcept {
    (void)attribute;
    (void)old;
    (void)now;
}

bool AttributeSet::CanExecute(AttributeExecution& execution) noexcept {
    (void)execution;
    return true;
}

void AttributeSet::OnEffectExecuted(const AttributeExecution& execution) noexcept {
    (void)execution;
}

AttributeStackRule AttributeSet::StackRule(const AttributeKey& attribute) const noexcept {
    (void)attribute;
    return AttributeStackRule::All;
}

} // namespace rocks
