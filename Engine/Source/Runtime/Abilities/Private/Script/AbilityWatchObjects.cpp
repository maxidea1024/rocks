// Sparks가 듣는 객체들이다(Docs/Design/Abilities 9.4절). AbilityScriptWatches와
// AbilityRestoreBoard가 만들고 붙잡는다.
#include "../AbilitySystemState.h"

#include <Abilities/Script/AbilityEventWatch.h>
#include <Abilities/Script/AbilityPreload.h>
#include <Abilities/Script/AbilityRestore.h>
#include <Abilities/Script/AttributeWatch.h>
#include <Abilities/Script/TagWatch.h>

namespace rocks {

// --- AttributeWatch ---

AttributeWatch::AttributeWatch(Allocator& allocator) noexcept : valueChanged(allocator) {
}

AttributeWatch::~AttributeWatch() noexcept = default;

float AttributeWatch::Value() const noexcept {
    const SharedPtr<detail::AbilitySystemState> state = state_.Lock();
    const detail::AttributeNode* const node =
        state ? state->Attributes().Find(attribute_) : nullptr;
    return node != nullptr ? node->value.currentValue : 0.0f;
}

float AttributeWatch::BaseValue() const noexcept {
    const SharedPtr<detail::AbilitySystemState> state = state_.Lock();
    const detail::AttributeNode* const node =
        state ? state->Attributes().Find(attribute_) : nullptr;
    return node != nullptr ? node->value.baseValue : 0.0f;
}

bool AttributeWatch::HasAttribute() const noexcept {
    const SharedPtr<detail::AbilitySystemState> state = state_.Lock();
    return state && state->Attributes().Find(attribute_) != nullptr;
}

// --- TagWatch ---

TagWatch::TagWatch(Allocator& allocator) noexcept : countChanged(allocator) {
}

TagWatch::~TagWatch() noexcept = default;

int32 TagWatch::Count() const noexcept {
    const SharedPtr<detail::AbilitySystemState> state = state_.Lock();
    return state ? static_cast<int32>(state->Tags()->Count(tag_)) : 0;
}

// --- AbilityEventWatch ---

AbilityEventWatch::AbilityEventWatch(Allocator& allocator) noexcept : received(allocator) {
}

AbilityEventWatch::~AbilityEventWatch() noexcept = default;

// --- AbilityPreload ---

AbilityPreload::AbilityPreload(Allocator& allocator) noexcept : finished(allocator) {
}

AbilityPreload::~AbilityPreload() noexcept = default;

void AbilityPreload::Release() noexcept {
    lease_.Reset();
    if (const SharedPtr<detail::AbilitySystemState> state = state_.Lock()) {
        state->ScriptWatches().Forget(Handle());
    }

    state_.Reset();
}

// --- AbilityRestore ---

AbilityRestore::AbilityRestore(Allocator& allocator) noexcept : finished(allocator) {
}

AbilityRestore::~AbilityRestore() noexcept = default;

} // namespace rocks
