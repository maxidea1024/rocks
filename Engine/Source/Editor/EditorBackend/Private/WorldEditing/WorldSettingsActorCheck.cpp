#include <EditorBackend/WorldEditing/WorldSettingsActorCheck.h>

#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::editor {

Result<bool> IsWorldSettingsActor(World& world, ObjectHandle object) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    return Result<bool>::Success(lease.Value().IsA(ObjectTypeIdOf<WorldSettings>()));
}

} // namespace rocks::editor
