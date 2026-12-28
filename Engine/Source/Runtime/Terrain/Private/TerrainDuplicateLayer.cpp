// 함께 복제한 지형을 따라가는 edit layer(Docs/Design/Terrain 19.5절).
#include <Base/Compiler.h>

#include "TerrainDuplicateLayer.h"

#if ROCKS_WITH_EDITOR_DATA

#include <Terrain/TerrainAllocator.h>
#include <World/ActorDuplicateContext.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

Result<void> FollowDuplicatedTerrain(World& world, ActorDuplicateContext& context,
                                     ObjectHandle actor, const SoftEntityId& terrain,
                                     Guid& editLayer) noexcept {
    if (terrain.IsNull()) {
        return Result<void>::Success();
    }

    auto reference = terrain.ToRef(TerrainAllocator());
    if (!reference) {
        return Result<void>::Failure(reference.Error());
    }

    auto level = world.GetActorLevel(actor);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    const ObjectHandle owner = world.Resolve(reference.Value(), level.Value());
    if (context.SourceOf(owner).IsNull()) {
        return Result<void>::Success();
    }

    auto fresh = context.FreshGuid(owner, editLayer);
    if (!fresh) {
        return Result<void>::Failure(fresh.Error());
    }

    editLayer = fresh.Value();
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
