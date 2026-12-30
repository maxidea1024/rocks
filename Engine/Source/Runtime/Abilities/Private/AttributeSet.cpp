#include "AttributeSetRecord.h"
#include "AttributeTable.h"
#include "Script/AbilitySystemScript.h"
#include "Script/AttributeScript.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeSet.h>
#include <Abilities/Script/AttributeScriptExecution.h>

namespace rocks {

using Receiver = detail::AttributeScriptFunction;

AttributeSet::AttributeSet(Allocator& allocator) noexcept : members_(allocator) {
}

AttributeSet::~AttributeSet() noexcept = default;

AbilitySystemComponent* AttributeSet::AbilitySystem() const noexcept {
    return record_ != nullptr ? &record_->table->Component() : nullptr;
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
    return detail::AttributeScript::Clamp(*this, record_, Receiver::ClampBase, attribute, value);
}

float AttributeSet::ClampCurrent(const AttributeKey& attribute, float value) const noexcept {
    return detail::AttributeScript::Clamp(*this, record_, Receiver::ClampCurrent, attribute, value);
}

void AttributeSet::OnBaseChanged(const AttributeKey& attribute, float old, float now) noexcept {
    detail::AttributeScript::TellChanged(*this, record_, Receiver::BaseChanged, attribute, old,
                                         now);
}

void AttributeSet::OnCurrentChanged(const AttributeKey& attribute, float old, float now) noexcept {
    detail::AttributeScript::TellChanged(*this, record_, Receiver::CurrentChanged, attribute, old,
                                         now);
}

bool AttributeSet::CanExecute(AttributeExecution& execution) noexcept {
    return detail::AttributeScript::CanExecute(*this, record_, execution);
}

void AttributeSet::OnEffectExecuted(const AttributeExecution& execution) noexcept {
    detail::AttributeScript::TellExecuted(*this, record_, execution);
}

AttributeStackRule AttributeSet::StackRule(const AttributeKey& attribute) const noexcept {
    return detail::AttributeScript::StackRule(*this, record_, attribute);
}

// --- Sparks가 재정의하는 함수 ---
//
// 재정의했을 때만 부르므로 이 본문은 돌지 않는다.

Result<float> AttributeSet::ReceiveClampBase(const AttributeRef&, float value) const noexcept {
    return Result<float>::Success(value);
}

Result<float> AttributeSet::ReceiveClampCurrent(const AttributeRef&, float value) const noexcept {
    return Result<float>::Success(value);
}

void AttributeSet::ReceiveBaseChanged(const AttributeRef&, float, float) noexcept {
}

void AttributeSet::ReceiveCurrentChanged(const AttributeRef&, float, float) noexcept {
}

Result<bool> AttributeSet::ReceiveCanExecute(const AttributeScriptExecution&) noexcept {
    return Result<bool>::Success(true);
}

Result<float>
AttributeSet::ReceiveExecutionMagnitude(const AttributeScriptExecution& execution) noexcept {
    return Result<float>::Success(execution.magnitude);
}

void AttributeSet::ReceiveEffectExecuted(const AttributeScriptExecution&) noexcept {
}

AttributeStackRule AttributeSet::ReceiveStackRule(const AttributeRef&) const noexcept {
    return AttributeStackRule::All;
}

// --- Sparks가 부르는 함수 ---

WeakObjectRef<AbilitySystemComponent> AttributeSet::ScriptAbilitySystem() const noexcept {
    const AbilitySystemComponent* const system = AbilitySystem();
    return WeakObjectRef<AbilitySystemComponent>(system != nullptr ? system->Handle()
                                                                   : ObjectHandle{});
}

AttributeRef AttributeSet::ScriptAttribute(StringView name) const noexcept {
    const detail::AttributeNode* const node =
        detail::AttributeScript::Find(record_, "Attribute", name);
    return node != nullptr ? detail::AttributeScript::RefTo(*node) : AttributeRef{};
}

bool AttributeSet::ScriptIsAttribute(const AttributeRef& attribute,
                                     StringView name) const noexcept {
    const detail::AttributeNode* const node =
        detail::AttributeScript::Find(record_, "IsAttribute", name);
    if (node == nullptr) {
        return false;
    }

    // 비었거나 사라진 수치는 어느 것도 아니다.
    const auto key =
        detail::AbilitySystemScript::Key(record_->table->Component().GetWorld(), attribute);
    return key && key.Value() == node->key;
}

} // namespace rocks
