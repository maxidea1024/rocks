#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/FindAbilitySystem.h>
#include <Abilities/IAbilitySystemOwner.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// object 자신과 거기 붙은 컴포넌트에서만 찾는다.
ObjectHandle FindAbilitySystemOn(World& world, ObjectHandle object) noexcept {
    {
        auto borrow = world.Resolve<Object>(object);
        if (!borrow) {
            return {};
        }

        const auto owner = ObjectCast<IAbilitySystemOwner>(borrow.Value());
        if (owner && owner.Value() != nullptr) {
            return owner.Value()->AbilitySystemHandle();
        }
    }

    return world.FindComponent<AbilitySystemComponent>(object);
}

} // namespace

ObjectHandle FindAbilitySystem(World& world, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return {};
    }

    const ObjectHandle own = FindAbilitySystemOn(world, object);
    if (!own.IsNull()) {
        return own;
    }

    const auto playerState = world.With<Pawn>(
        object, [](const Pawn& pawn) noexcept { return pawn.PlayerStateHandle(); });
    return playerState && !playerState.Value().IsNull()
               ? FindAbilitySystemOn(world, playerState.Value())
               : ObjectHandle{};
}

} // namespace rocks
