#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/FindAbilitySystem.h>
#include <Abilities/IAbilitySystemOwner.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Core/Optional.h>
#include <Object/Interface.h>
#include <Object/ObjectAccessContext.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// object 자신과 거기 붙은 컴포넌트에서만 찾는다. 비었으면 다른 곳을 더 찾아도 된다.
// IAbilitySystemOwner의 답은 null이어도 답이다.
Optional<ObjectHandle> FindAbilitySystemOn(World& world, ObjectHandle object) noexcept {
    if (world.IsDestroyRequested(object)) {
        return ObjectHandle{};
    }

    {
        auto borrow = world.Resolve<Object>(object);
        if (!borrow) {
            return ObjectHandle{};
        }

        const auto owner = ObjectCast<IAbilitySystemOwner>(borrow.Value());
        if (owner && owner.Value() != nullptr) {
            const ObjectHandle answer = owner.Value()->AbilitySystemHandle();
            return world.IsDestroyRequested(answer) ? ObjectHandle{} : answer;
        }
    }

    const ObjectHandle attached = world.FindComponent(object, TypeIdOf<AbilitySystemComponent>());
    return attached.IsNull() ? Optional<ObjectHandle>{} : Optional<ObjectHandle>(attached);
}

} // namespace

ObjectHandle FindAbilitySystem(World& world, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return {};
    }

    // 부르는 쪽이 다른 Registry의 문맥(에셋 객체의 콜백)에 있을 수 있다.
    const ObjectAccessScope scope(world.Access());
    const Optional<ObjectHandle> own = FindAbilitySystemOn(world, object);
    if (own.HasValue()) {
        return own.Value();
    }

    const auto playerState = world.With<Pawn>(
        object, [](const Pawn& pawn) noexcept { return pawn.PlayerStateHandle(); });
    return playerState && !playerState.Value().IsNull()
               ? FindAbilitySystemOn(world, playerState.Value()).ValueOr(ObjectHandle{})
               : ObjectHandle{};
}

} // namespace rocks
