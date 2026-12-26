// Inspector가 보이는 지형 Actor들의 덮어쓰기와 값(Docs/Design/Terrain 9.8.5절).
#include "TerrainProxySelection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "../../TerrainLevelStreaming.h"
#include "TerrainProxyDetails.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainRegion.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <World/World.h>

namespace rocks {

TerrainProxySelection::TerrainProxySelection(WeakPtr<TerrainProxyDetails> details,
                                             const ObjectRegistry& registry) noexcept
    : details_(Move(details)), registry_(&registry) {
}

World* TerrainProxySelection::FindWorld() const noexcept {
    const SharedPtr<TerrainProxyDetails> details = details_.Lock();
    return details ? details->Service().FindOpenWorld(*registry_).world : nullptr;
}

const TerrainInfo* TerrainProxySelection::FindInfo(World& world, ObjectHandle proxy) noexcept {
    const auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    auto guid = world.With<TerrainProxy>(
        proxy, [](const TerrainProxy& value) noexcept { return value.terrainGuid; });
    const TerrainInfo* info =
        subsystem != nullptr && guid ? subsystem->FindInfo(guid.Value()) : nullptr;
    return info != nullptr && info->IsRegistered(proxy) ? info : nullptr;
}

Result<bool> TerrainProxySelection::Assign(Span<const ObjectHandle> proxies) noexcept {
    World* const world = FindWorld();
    if (world == nullptr) {
        return Result<bool>::Success(false);
    }

    for (const ObjectHandle proxy : proxies) {
        auto isRegion = world->With<TerrainProxy>(
            proxy, [](TerrainProxy& value) noexcept { return value.AsRegion() != nullptr; });
        if (!isRegion) {
            return Result<bool>::Success(false);
        }

        auto added = proxies_.TryPushBack(proxy);
        if (added && isRegion.Value()) {
            added = regions_.TryPushBack(proxy);
        }

        if (!added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(!proxies_.IsEmpty());
}

bool TerrainProxySelection::HasStreamingLevel() const noexcept {
    World* const world = FindWorld();
    if (world == nullptr) {
        return false;
    }

    for (const ObjectHandle proxy : proxies_) {
        const auto level = world->GetActorLevel(proxy);
        if (level && IsStreamingTerrainLevel(*world, level.Value())) {
            return true;
        }
    }

    return false;
}

// --- 덮어쓰기

ui::CheckState TerrainProxySelection::OverrideState(StringView name) const noexcept {
    World* const world = FindWorld();
    bool hasOverridden = false;
    bool hasInherited = false;
    for (usize index = 0; world != nullptr && index < regions_.Size(); ++index) {
        // 지운 region은 세지 않는다.
        const auto isOverridden =
            world->With<TerrainRegion>(regions_[index], [&](const TerrainRegion& region) noexcept {
                return region.IsOverridden(name);
            });
        hasOverridden |= isOverridden && isOverridden.Value();
        hasInherited |= isOverridden && !isOverridden.Value();
    }

    return hasOverridden && hasInherited ? ui::CheckState::Indeterminate
                                         : ui::ToCheckState(hasOverridden);
}

Result<void> TerrainProxySelection::WriteOverrides(World& world, StringView name,
                                                   bool isOverridden) noexcept {
    // 지형마다 한 번에 바꾼다. 고른 region의 지형은 보통 하나다.
    Array<const TerrainInfo*> terrains(TerrainAllocator());
    for (const ObjectHandle region : regions_) {
        const TerrainInfo* info = FindInfo(world, region);
        if (info == nullptr || info->Owner().IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = terrains.TryPushBack(info); !added) {
            return added;
        }
    }

    Array<ObjectHandle> group(TerrainAllocator());
    for (usize first = 0; first < terrains.Size(); ++first) {
        const TerrainInfo* const terrain = terrains[first];
        if (terrain == nullptr) {
            continue;
        }

        group.Clear();
        for (usize index = first; index < terrains.Size(); ++index) {
            if (terrains[index] != terrain) {
                continue;
            }

            terrains[index] = nullptr;
            if (auto added = group.TryPushBack(regions_[index]); !added) {
                return added;
            }
        }

        const auto written = SetTerrainSharedPropertyOverride(world, terrain->Owner(), group.View(),
                                                              name, isOverridden, EditOrigin::User);
        if (!written || written.Value().failed != 0) {
            return Result<void>::Failure(written ? written.Value().firstError : written.Error());
        }
    }

    return Result<void>::Success();
}

void TerrainProxySelection::SetOverridden(StringView name, bool isOverridden,
                                          StringView title) noexcept {
    const SharedPtr<TerrainProxyDetails> details = details_.Lock();
    if (!details) {
        return;
    }

    const TerrainEditorWorldService::OpenWorld open = details->Service().FindOpenWorld(*registry_);
    if (open.world == nullptr) {
        return;
    }

    editor::TransactionScope scope(*open.history, title);
    if (!scope.IsOpen()) {
        // 까닭은 범위가 남겼다.
        return;
    }

    if (auto written = WriteOverrides(*open.world, name, isOverridden); !written) {
        Log::Warning(LogTerrainEditor,
                     "The override of the terrain property '{Name}' could not be changed: {Error}",
                     name, ErrorCodeName(written.Error()));
        if (auto cancelled = scope.Cancel(); !cancelled) {
            Log::Error(LogTerrainEditor,
                       "The failed override change could not be taken back: {Error}",
                       ErrorCodeName(cancelled.Error()));
        }
    }
}

// --- 값

TerrainPolyteGroupCounts TerrainProxySelection::PolyteCounts() const noexcept {
    TerrainPolyteGroupCounts total;
    World* const world = FindWorld();
    const auto* terrains =
        world != nullptr ? world->GetSubsystem<TerrainWorldSubsystem>() : nullptr;
    if (terrains == nullptr) {
        return total;
    }

    for (const ObjectHandle proxy : proxies_) {
        const TerrainPolyteGroupCounts counts = terrains->Polyte().Counts(*world, proxy);
        for (usize state = 0; state < TerrainPolyteGroupStateCount; ++state) {
            total.groups[state] += counts.groups[state];
        }
    }

    return total;
}

const TerrainProxyInformation* TerrainProxySelection::Information() noexcept {
    World* const world = FindWorld();
    const TerrainInfo* const info =
        world != nullptr && !proxies_.IsEmpty() ? FindInfo(*world, proxies_[0]) : nullptr;
    if (info == nullptr || info->Owner().IsNull()) {
        key_ = {};
        information_.Reset();
        return nullptr;
    }

    const InformationKey key{.serial = info->Serial(),
                             .componentsRevision = info->ComponentsRevision(),
                             .regionCount = info->RegionCount(),
                             .owner = info->Owner()};
    if (!(key == key_)) {
        key_ = key;
        information_.Reset();
        bool isOneTerrain = true;
        for (const ObjectHandle proxy : proxies_) {
            isOneTerrain = isOneTerrain && info->IsRegistered(proxy);
        }

        if (isOneTerrain) {
            information_ = ReadTerrainProxyInformation(*info, proxies_.View());
        }
    }

    return information_ ? &*information_ : nullptr;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
