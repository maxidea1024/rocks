#include <Gameplay/FindTagOwner.h>
#include <Gameplay/Pawn.generated.h>
#include <Object/Interface.h>
#include <Object/ObjectAccessContext.h>
#include <Tags/ITagOwner.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// object 자신과 거기 붙은 컴포넌트에서만 찾는다.
ObjectHandle FindTagOwnerOn(World& world, ObjectHandle object) noexcept {
    if (world.IsDestroyRequested(object)) {
        return {};
    }

    {
        auto borrow = world.Resolve<Object>(object);
        if (!borrow) {
            return {};
        }

        const auto owner = ObjectCast<tags::ITagOwner>(borrow.Value());
        if (owner && owner.Value() != nullptr) {
            return object;
        }
    }

    return world.FindComponent(object, TypeIdOf<tags::ITagOwner>());
}

} // namespace

ObjectHandle FindTagOwner(World& world, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return {};
    }

    // 부르는 쪽이 다른 Registry의 문맥(에셋 객체의 콜백)에 있을 수 있다.
    const ObjectAccessScope scope(world.Access());
    const ObjectHandle own = FindTagOwnerOn(world, object);
    if (!own.IsNull()) {
        return own;
    }

    const auto playerState = world.With<Pawn>(
        object, [](const Pawn& pawn) noexcept { return pawn.PlayerStateHandle(); });
    return playerState && !playerState.Value().IsNull() ? FindTagOwnerOn(world, playerState.Value())
                                                        : ObjectHandle{};
}

} // namespace rocks
