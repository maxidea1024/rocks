#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/FindAbilitySystem.h>
#include <Abilities/SendAbilityEvent.h>
#include <World/World.h>

namespace rocks {

Result<uint32> SendAbilityEvent(World& world, ObjectHandle target,
                                const AbilityEventData& event) noexcept {
    const ObjectHandle found = FindAbilitySystem(world, target);
    if (found.IsNull()) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    return world.With<AbilitySystemComponent>(
        found,
        [&](AbilitySystemComponent& abilities) noexcept { return abilities.SendEvent(event); });
}

} // namespace rocks
