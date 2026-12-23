// 새 지형 주인 채우기(Docs/Design/Terrain 8.5절, 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainRegistrySubobject.h"
#include "../TerrainToolsLog.h"
#include "TerrainComponentSetup.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainOwnerSetup.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainAddOwnerComponent(World& world, ObjectHandle actor, const TerrainSizing& sizing,
                                      IntVec2 key, TerrainComponentEditData&& editData) noexcept {
    auto added = world.AddComponent<TerrainComponent>(actor);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const int32 quads = sizing.ComponentSizeQuads();
    const IntVec2 base(key.x * quads, key.y * quads);
    const TerrainComponentPlacement placement{base, quads, sizing.subsectionSizeQuads,
                                              sizing.numSubsections};
    if (auto set = TerrainSetupComponent(world, added.Value(), placement, Move(editData)); !set) {
        return set;
    }

    auto collision = world.AddComponent<TerrainCollisionComponent>(actor);
    if (!collision) {
        return Result<void>::Failure(collision.Error());
    }

    return TerrainSetupCollision(world, collision.Value(), base);
}

Result<ObjectHandle> TerrainAddOwnerLayer(World& world, ObjectHandle actor, TypeId type) noexcept {
    using LayerResult = Result<ObjectHandle>;
    auto lease = world.Objects().AcquireRegisteredType(world.Access(), type);
    if (!lease) {
        return LayerResult::Failure(lease.Error());
    }

    String name(TerrainAllocator());
    if (auto named = TerrainLayerOpsUniqueObjectName(world, actor, lease.Value(), name); !named) {
        return LayerResult::Failure(named.Error());
    }

    auto made = TerrainCreateRegistrySubobject(world, actor, type, name.View());
    if (!made) {
        return made;
    }

    auto linked = world.With<Terrain>(actor, [&](Terrain& owner) noexcept {
        return world.Objects().AddReference(world.Access(), actor, owner.editLayers, made.Value());
    });
    return linked ? LayerResult::Success(made.Value()) : LayerResult::Failure(linked.Error());
}

Result<void> TerrainCheckOwnerRegistered(World& world, const TerrainWorldSubsystem& subsystem,
                                         const Guid& terrainGuid, ObjectHandle terrain,
                                         usize componentCount, TerrainChangeSink& sink) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    const usize registered = info != nullptr ? info->ComponentCount() : 0;
    const usize collisions = info != nullptr ? info->CollisionComponentCount() : 0;
    if (info != nullptr && info->Owner() == terrain && registered == componentCount &&
        collisions == componentCount) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainTools,
               "Terrain creation could not register the terrain: the terrain index has {Count} of "
               "{Expected} components and {Collisions} collision components{Owner}",
               registered, componentCount, collisions,
               info != nullptr && info->Owner() == terrain ? StringView()
                                                           : StringView(" and not the owner"));
    if (auto destroyed = sink.DestroyActor(world, terrain); !destroyed) {
        Log::Error(LogTerrainTools,
                   "Terrain creation could not destroy the terrain owner it failed to register: "
                   "{Error}",
                   ErrorCodeName(destroyed.Error()));
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
