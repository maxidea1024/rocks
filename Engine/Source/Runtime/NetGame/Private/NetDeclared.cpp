#include "NetDeclared.h"

#include <NetGame/NetComponentState.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::net {

uint32 FindDeclared(World& world, ObjectHandle actor, ObjectHandle component) noexcept {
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
            return static_cast<uint32>(index);
        }
    }

    return NetComponentState::NotDeclared;
}

ObjectHandle DeclaredAt(World& world, ObjectHandle actor, uint32 index) noexcept {
    DeclaredSubobjectValue declared[MaxClassSubobjects];
    auto count = world.Objects().ReadDeclaredSubobjects(world.Access(), actor, declared);
    return count && index < count.Value() ? declared[index].object : ObjectHandle{};
}

} // namespace rocks::net
