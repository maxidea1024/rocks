// 도구가 고칠 수 있는 edit layer인지 보기(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditLayerOpsShared.h"

#include <Core/Error.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainToolLayer.h>
#include <World/World.h>

namespace rocks {

Result<TerrainEditLayerRefusal> TerrainLayerOpsToolRefusal(World& world,
                                                           ObjectHandle layer) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    auto facts = TerrainLayerOpsReadFacts(world, layer);
    if (!facts) {
        return RefusalResult::Failure(facts.Error());
    }

    if (!facts.Value().visible) {
        return RefusalResult::Success(TerrainEditLayerRefusal::Hidden);
    }

    if (facts.Value().locked) {
        return RefusalResult::Success(TerrainEditLayerRefusal::Locked);
    }

    auto type = world.Objects().AcquireType(world.Access(), layer);
    if (!type) {
        return RefusalResult::Failure(type.Error());
    }

    if (type.Value().IsA(GeneratedType<TerrainSplineLayer>::Id())) {
        return RefusalResult::Success(TerrainEditLayerRefusal::ReservedForSplines);
    }

    return RefusalResult::Success(facts.Value().editingTools
                                      ? TerrainEditLayerRefusal::None
                                      : TerrainEditLayerRefusal::EditingUnsupported);
}

Result<TerrainEditLayerRefusal> CheckTerrainToolLayer(World& world, const Guid& terrainGuid,
                                                      const Guid& layerGuid) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr || info->Owner().IsNull()) {
        return RefusalResult::Failure(ErrorCode::NotFound);
    }

    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, info->Owner(), layerGuid, stack); !opened) {
        return RefusalResult::Failure(opened.Error());
    }

    return TerrainLayerOpsToolRefusal(world, stack.layers[stack.target]);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
