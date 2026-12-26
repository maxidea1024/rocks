#pragma once

#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"
#include "WatchFromTask.h"

#include <Abilities/AttributeKey.h>

namespace rocks::detail {

// system의 attribute가 바뀌면 function을 부르게 한다. 오류: 그 수치가 없으면 NotFound, 나머지는
// WatchFromTask와 같다.
template <class Call>
Result<AbilityWatchHandle>
WatchAttributeFromTask(World& world, ObjectHandle system, Allocator& allocator,
                       const AttributeKey& attribute, Call&& function) noexcept {
    return WatchFromTask<AbilitySystemComponent::AttributeWatcher>(
        world, system, allocator, Forward<Call>(function),
        [&](AbilitySystemComponent& component, auto&& made) noexcept {
            return component.Attribute(attribute).HasValue()
                       ? component.WatchAttribute(attribute, Move(made))
                       : Result<AbilityWatchHandle>::Failure(ErrorCode::NotFound);
        });
}

// system의 attribute의 지금 값이다. 컴포넌트나 수치가 없으면 비었다.
inline Optional<float> CurrentAttribute(World& world, ObjectHandle system,
                                        const AttributeKey& attribute) noexcept {
    Optional<float> current;
    (void)world.With<AbilitySystemComponent>(
        system, [&](const AbilitySystemComponent& component) noexcept {
            if (const auto value = component.Attribute(attribute); value.HasValue()) {
                current = value.Value().currentValue;
            }
        });
    return current;
}

// system의 attribute가 든 묶음 객체다. 묶음이 없으면 null이다. 묶음이 붙고 떨어지는 것은 알리지
// 않으므로, 값이 바뀌었을 때 이것이 달라졌는지로 안다.
inline ObjectHandle AttachedSetOf(World& world, ObjectHandle system,
                                  const AttributeKey& attribute) noexcept {
    const SharedPtr<AbilitySystemState> state = AbilitySystemAccess::StateOf(world, system);
    const AttributeNode* const node = state ? state->Attributes().Find(attribute) : nullptr;
    return node != nullptr && node->set != nullptr ? node->set->object : ObjectHandle{};
}

} // namespace rocks::detail
