// 저장 전 Polyte 메시 묶음(Docs/Design/Terrain 16.7절).
#include "TerrainPolyteSaving.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Polyte/TerrainPolyteGroup.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Polyte/TerrainPolyteGroupBuild.h>
#include <World/World.h>

namespace rocks {

namespace {

bool IsActorOfLevelAsset(World& world, ObjectHandle actor, AssetId asset) noexcept {
    auto level = world.GetActorLevel(actor);
    auto found =
        level ? world.GetLevelAsset(level.Value()) : Result<AssetId>::Failure(level.Error());
    return found && found.Value() == asset;
}

bool SamePolyteGroups(const Array<TerrainPolyteGroup>& left,
                      const Array<TerrainPolyteGroup>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const TerrainPolyteGroup& a = left[index];
        const TerrainPolyteGroup& b = right[index];
        if (a.level.asset != b.level.asset || a.firstCell != b.firstCell ||
            !(a.settings == b.settings) || !(a.contentHash == b.contentHash) ||
            a.isEmpty != b.isEmpty) {
            return false;
        }
    }

    return true;
}

// 고쳤으면 참이다.
Result<bool> SaveProxyPolyteGroups(World& world, ObjectHandle proxy, AssetId level) noexcept {
    auto enabled = world.With<TerrainProxy>(
        proxy, [](const TerrainProxy& value) noexcept { return value.enablePolyte; });
    if (!enabled) {
        return enabled;
    }

    Array<TerrainPolyteGroup> groups(TerrainAllocator());
    if (enabled.Value()) {
        if (auto built = BuildTerrainPolyteGroups(world, proxy, level, groups); !built) {
            return Result<bool>::Failure(built.Error());
        }
    }

    return world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
        if (SamePolyteGroups(value.polyteGroups, groups)) {
            return false;
        }

        value.polyteGroups = Move(groups);
        return true;
    });
}

} // namespace

uint32 SaveTerrainPolyteGroups(World& world, AssetId level) noexcept {
    auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    if (terrains == nullptr) {
        return 0;
    }

    uint32 changed = 0;
    for (usize index = 0; index < terrains->InfoCount(); ++index) {
        const TerrainInfo& info = terrains->InfoAt(index);
        for (const ObjectHandle proxy : info.Proxies()) {
            if (!IsActorOfLevelAsset(world, proxy, level)) {
                continue;
            }

            auto saved = SaveProxyPolyteGroups(world, proxy, level);
            if (saved) {
                changed += saved.Value() ? 1 : 0;
                continue;
            }

            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain}: actor (slot {Slot}) is saved with its previous "
                         "Polyte meshes, and the level cannot be cooked until it is saved again: "
                         "{Error}",
                         info.TerrainGuid(), proxy.slot, ErrorCodeName(saved.Error()));
        }
    }

    if (changed != 0) {
        terrains->PolyteGroupsChanged();
    }

    return changed;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
