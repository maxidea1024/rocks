#include "AvatarMovement.h"

#include <Base/InitializerList.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <World/World.h>

namespace rocks::detail {

ObjectHandle CharacterMovementOf(World& world, ObjectHandle character) noexcept {
    const auto movement = world.With<Character>(
        character, [](const Character& value) noexcept { return value.CharacterMovementHandle(); });
    return movement ? movement.Value() : ObjectHandle{};
}

void ChangeMovementMode(World& world, ObjectHandle movement, MovementMode mode,
                        const Optional<MovementMode>& onlyFrom) noexcept {
    (void)world.With<CharacterMovementComponent>(
        movement, [&](CharacterMovementComponent& value) noexcept {
            if (!onlyFrom.HasValue() || value.GetMovementMode() == onlyFrom.Value()) {
                value.SetMovementMode(mode);
            }
        });
}

Optional<MovementModeChange> CurrentMovementMode(World& world, ObjectHandle movement) noexcept {
    MovementModeChange mode;
    const auto read = world.With<CharacterMovementComponent>(
        movement, [&](const CharacterMovementComponent& value) noexcept {
            mode.now = value.GetMovementMode();
            mode.nowCustom = value.CustomMovementMode();
        });
    return read ? Optional<MovementModeChange>(mode) : Optional<MovementModeChange>();
}

} // namespace rocks::detail
