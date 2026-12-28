#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptAccess.h"

#include <Core/Assert.h>
#include <Core/Error.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainToolLayer.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainSculptAccess::Check(World& world, const Guid& terrainGuid,
                                        const Guid& layerGuid) noexcept {
    // 편집 소스는 EditObjects를 거치지 않으므로 편집 진입을 직접 본다.
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return Result<void>::Failure(entered.Error());
    }

    auto refusal = CheckTerrainToolLayer(world, terrainGuid, layerGuid);
    if (!refusal) {
        return Result<void>::Failure(refusal.Error());
    }

    return refusal.Value() == TerrainEditLayerRefusal::None
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::PermissionDenied);
}

Result<void> TerrainSculptAccess::RequestMerges(World& world, const Guid& terrainGuid,
                                                const IntRect& changed,
                                                TerrainMergeKind kind) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    ROCKS_ASSERT(subsystem != nullptr);
    const TerrainInfo* info = subsystem->FindInfo(terrainGuid);
    ROCKS_ASSERT(info != nullptr);
    const TerrainVertexRect vertices = Inclusive(changed);
    const int32 quads = info->ComponentSizeQuads();
    const IntVec2 first = TerrainWorldEdit::FirstKey(vertices, quads);
    const IntVec2 last = TerrainWorldEdit::LastKey(vertices, quads);
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            const ObjectHandle component = info->FindComponent(IntVec2(x, y));
            if (component.IsNull()) {
                continue;
            }

            if (auto requested = subsystem->RequestMerge(terrainGuid, component, kind);
                !requested) {
                return Result<void>::Failure(requested.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
