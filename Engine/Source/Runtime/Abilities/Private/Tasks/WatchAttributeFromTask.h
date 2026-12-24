#pragma once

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

} // namespace rocks::detail
