#include "NetDeclared.h"

#include <NetGame/NetComponentState.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::net {

static_assert(MaxClassSubobjects <= NetPlacement::MaxDeclared);

uint32 FindDeclared(World& world, ObjectHandle actor, ObjectHandle component) noexcept {
    if (world.IsActorPlacedInNetLevel(actor)) {
        const uint32 number =
            world.GetOwningActor(component) == actor ? world.GetPlacedIndex(component) : 0;
        return number <= NetPlacement::MaxDeclared ? number : NetComponentState::NotDeclared;
    }

    ObjectRegistry& objects = world.Objects();
    auto type = objects.AcquireType(world.Access(), actor);
    auto actual = objects.AcquireType(world.Access(), component);
    if (!type || !actual) {
        return NetComponentState::NotDeclared;
    }

    DeclaredSubobjectValue declared[MaxClassSubobjects];
    auto count = objects.ReadDeclaredSubobjects(world.Access(), actor, declared);
    for (usize index = 0; count && index < count.Value(); ++index) {
        if (declared[index].object == component &&
            type.Value().Schema().subobjects[index].type == actual.Value().Id()) {
            return static_cast<uint32>(index + 1);
        }
    }

    return NetComponentState::NotDeclared;
}

ObjectHandle DeclaredAt(World& world, ObjectHandle actor, uint32 number) noexcept {
    if (number == NetComponentState::NotDeclared || number > NetPlacement::MaxDeclared) {
        return ObjectHandle{};
    }

    if (world.IsActorPlacedInNetLevel(actor)) {
        return world.FindPlacedComponent(actor, static_cast<uint16>(number));
    }

    DeclaredSubobjectValue declared[MaxClassSubobjects];
    auto count = world.Objects().ReadDeclaredSubobjects(world.Access(), actor, declared);
    return count && number <= count.Value() ? declared[number - 1].object : ObjectHandle{};
}

} // namespace rocks::net
