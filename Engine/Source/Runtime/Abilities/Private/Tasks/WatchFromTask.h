#pragma once

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks::detail {

// system이 가리키는 AbilitySystemComponent에 function을 건다. watch(component, Watcher&&)가 건
// 결과를 돌려준다. 오류: 컴포넌트가 사라졌으면 World::With의 것, watch의 것, 할당 실패.
//
// 사용 예:
//   auto watch = WatchFromTask<AbilitySystemComponent::AbilityWatcher>(
//       world, system_, TaskAllocator(), [this](const AbilityEvent& event) noexcept { ... },
//       [](AbilitySystemComponent& system, auto&& function) noexcept {
//           return system.WatchAbilities(Move(function));
//       });
template <class Watcher, class Call, class Watch>
Result<AbilityWatchHandle> WatchFromTask(World& world, ObjectHandle system, Allocator& allocator,
                                         Call&& function, const Watch& watch) noexcept {
    auto made = Watcher::TryCreate(allocator, Forward<Call>(function));
    if (!made) {
        return Result<AbilityWatchHandle>::Failure(made.Error());
    }

    return world.With<AbilitySystemComponent>(
        system, [&](AbilitySystemComponent& component) noexcept -> Result<AbilityWatchHandle> {
            return watch(component, Move(made.Value()));
        });
}

} // namespace rocks::detail
