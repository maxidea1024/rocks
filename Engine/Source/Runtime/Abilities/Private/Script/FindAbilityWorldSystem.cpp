#include "FindAbilityWorldSystem.h"

#include <Abilities/Script/AbilityWorldSystem.generated.h>
#include <Abilities/Script/AbilityWorldSystem.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <World/World.h>

namespace rocks::detail {

ObjectHandle FindAbilityWorldSystem(World& world) noexcept {
    ScriptWorldSubsystem* const scripts = world.GetSubsystem<ScriptWorldSubsystem>();
    return scripts != nullptr ? scripts->FindOrCreateSystem(TypeIdOf<AbilityWorldSystem>())
                              : ObjectHandle{};
}

} // namespace rocks::detail
