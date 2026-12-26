#include "AbilityScriptValues.h"

#include <Abilities/AbilityCueParameters.h>
#include <Abilities/Script/AbilityScriptCue.h>

namespace rocks {

AbilityScriptCue AbilityScriptCue::From(World& world,
                                        const AbilityCueParameters& parameters) noexcept {
    AbilityScriptCue made;
    made.normalizedMagnitude = parameters.normalizedMagnitude;
    made.rawMagnitude = parameters.rawMagnitude;
    made.level = parameters.level;
    made.instigator = WeakObjectRef<Actor>(parameters.instigator);
    made.causer = WeakObjectRef<Actor>(parameters.causer);
    made.sourceObject = detail::AbilityScriptValues::ToObject(world, parameters.sourceObject);
    made.attachComponent = WeakObjectRef<SceneComponent>(parameters.attachComponent);
    made.location = parameters.location;
    made.normal = parameters.normal;
    made.surfaceType = parameters.surfaceType;
    return made;
}

AbilityCueParameters AbilityScriptCue::ToParameters() const noexcept {
    AbilityCueParameters made;
    made.normalizedMagnitude = normalizedMagnitude;
    made.rawMagnitude = rawMagnitude;
    made.level = level;
    made.instigator = instigator.Handle();
    made.causer = causer.Handle();
    made.sourceObject = sourceObject.Handle();
    made.attachComponent = attachComponent.Handle();
    made.location = location;
    made.normal = normal;
    made.surfaceType = surfaceType;
    return made;
}

} // namespace rocks
