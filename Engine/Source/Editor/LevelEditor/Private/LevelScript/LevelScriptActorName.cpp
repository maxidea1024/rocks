#include "LevelScriptActorName.h"

#include "LevelScriptSources.h"

#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

Result<void> ReadActorName(World& world, ObjectHandle actor, String& out) noexcept {
    Result<void> named = Result<void>::Success();
    auto read = world.With<Actor>(
        actor, [&](Actor& value) noexcept { named = out.TryAssign(value.Label()); });
    if (!read || !named || !out.IsEmpty()) {
        return read ? Move(named) : Move(read);
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    return lease ? out.TryAssign(LevelScriptTypeName(lease.Value().Schema()))
                 : Result<void>::Failure(lease.Error());
}

} // namespace rocks::editor
