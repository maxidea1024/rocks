#include <EditorBackend/WorldEditing/LevelScriptActorCheck.h>

#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>

namespace rocks::editor {

Result<bool> IsLevelScriptActor(World& world, ObjectHandle object) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    return Result<bool>::Success(lease.Value().IsA(ObjectTypeIdOf<LevelScript>()));
}

} // namespace rocks::editor
