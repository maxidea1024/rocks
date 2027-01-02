// DynamicModifiersOnly의 tile을 저장한 표면에서 다시 짓는다(Docs/Design/Navigation 14.5절).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavCoordinates.h"
#include "NavDebugCollection.h"
#include "NavDebugElements.h"
#include "NavDynamicState.h"
#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavMeshState.h"
#include "NavTileLayers.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Navigation/NavMeshBuilder.h>

namespace rocks {

bool NavigationWorldSubsystem::BuildsFromSurfaces() const noexcept {
    return runtimeGeneration_ == NavRuntimeGeneration::DynamicModifiersOnly && !activeTiles_;
}

Result<navigation::NavTileSource>
NavigationWorldSubsystem::ListTileLayers(usize agent, NavTileCoord coord,
                                         navigation::NavTileLayers& layers) const noexcept {
    using Source = navigation::NavTileSource;
    layers.entries.Clear();
    layers.stored = navigation::NavNoLayer;
    if (runtimeGeneration_ != NavRuntimeGeneration::DynamicModifiersOnly) {
        return Result<Source>::Success(Source::Geometry);
    }

    const NavMesh& navMesh = navMeshes_[agent];
    const uint64 key = navigation::TileKeyOf(coord);
    const Array<navigation::NavTileLayer>* stack =
        levelData_ ? levelData_->agents[agent].stacks.Find(key) : nullptr;
    if (stack == nullptr) {
        // 활성 tile 모드는 켜진 좌표를 그때의 형상으로 짓고, 그 뒤 modifier가 바뀌면 그 표면을
        // 쓴다.
        SharedPtr<const navigation::NavTileSurface> surface =
            NavMeshBuilder::TileSurface(navMesh, coord);
        const bool geometry =
            activeTiles_ && (!surface || dynamic_->pending[agent].fromGeometry.Contains(
                                             navigation::PendingTileKey(coord)));
        if (geometry || !surface) {
            return Result<Source>::Success(geometry ? Source::Geometry : Source::Keep);
        }

        navigation::NavTileLayers::Entry entry;
        entry.surface = Move(surface);
        return layers.entries.TryPushBack(Move(entry))
                   ? Result<Source>::Success(Source::Surfaces)
                   : Result<Source>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = stack->Size(); i > 0; --i) {
        const navigation::NavTileLayer& layer = (*stack)[i - 1];
        navigation::NavTileLayers::Entry entry;
        entry.surface =
            layer.owner.IsNull() ? NavMeshBuilder::TileSurface(navMesh, coord) : layer.surface;
        entry.layer = i - 1;
        if (!entry.surface) {
            if (!layer.shown && layer.tile.IsEmpty()) {
                continue;
            }

            layers.stored = i - 1;
            break;
        }

        if (!layers.entries.TryPushBack(Move(entry))) {
            return Result<Source>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 이미 보이는 tile뿐이면 바꿀 것이 없다.
    const bool keeps = layers.entries.IsEmpty() &&
                       (layers.stored == navigation::NavNoLayer || (*stack)[layers.stored].shown);
    return Result<Source>::Success(keeps ? Source::Keep : Source::Surfaces);
}

bool NavigationWorldSubsystem::ResolveLayerTile(usize agent, NavTileCoord coord,
                                                navigation::NavLayerTile& built) noexcept {
    if (!built.stored) {
        return true;
    }

    navigation::NavTileLayer& layer =
        (*levelData_->agents[agent].stacks.Find(navigation::TileKeyOf(coord)))[built.layer];
    if (layer.shown) {
        return false;
    }

    built.tile = Move(layer.tile);
    built.stored = false;
    return true;
}

Result<void> NavigationWorldSubsystem::CommitLayerTiles(usize agent, Span<NavTileData> tiles,
                                                        Span<const usize> layers) noexcept {
    if (!levelData_ || agent >= levelData_->agents.Size() ||
        levelData_->agents[agent].stacks.IsEmpty()) {
        return CommitRebuiltTiles(agent, tiles);
    }

    NavMesh& navMesh = navMeshes_[agent];
    auto& stacks = levelData_->agents[agent].stacks;
    Result<void> committed = Result<void>::Success();
    // commit은 tiles의 차례를 바꿀 수 있어 보이는 항목을 먼저 정한다.
    for (usize i = 0; i < tiles.Size() && committed; ++i) {
        const NavTileCoord coord = tiles[i].Coord();
        Array<navigation::NavTileLayer>* stack = stacks.Find(navigation::TileKeyOf(coord));
        if (stack == nullptr) {
            continue;
        }

        const usize shown = navigation::ShownLayerOf(*stack);
        const usize target = tiles[i].IsEmpty() ? stack->Size() : layers[i];
        if (shown == target) {
            continue;
        }

        if (shown < stack->Size()) {
            Result<NavTileData> taken = NavMeshBuilder::TakeTile(navMesh, coord);
            if (!taken) {
                committed = Result<void>::Failure(taken.Error());
                break;
            }

            // 아래 항목이 보이게 되면 위 항목은 지금 비어 있다.
            if (target < stack->Size() && target > shown) {
                (*stack)[shown].tile = Move(taken.Value());
            }

            (*stack)[shown].shown = false;
        }

        if (target < stack->Size()) {
            (*stack)[target].shown = true;
            (*stack)[target].tile = NavTileData();
        }
    }

    if (committed) {
        committed = CommitRebuiltTiles(agent, tiles);
    }

    // 붙지 못한 tile은 쌓기에 되돌린다. 표면이 없는 항목은 그 byte가 전부다.
    for (NavTileData& tile : tiles) {
        if (tile.IsEmpty() || navigation::HasTileAt(navMesh, tile.Coord())) {
            continue;
        }

        if (auto* stack = stacks.Find(navigation::TileKeyOf(tile.Coord())); stack != nullptr) {
            const usize shown = navigation::ShownLayerOf(*stack);
            if (shown < stack->Size()) {
                (*stack)[shown].shown = false;
                (*stack)[shown].tile = Move(tile);
            }
        }
    }

    return committed;
}

bool NavigationWorldSubsystem::DropCorruptSurface(usize agent, NavTileCoord coord,
                                                  usize layer) noexcept {
    Array<navigation::NavTileLayer>* stack =
        levelData_ ? levelData_->agents[agent].stacks.Find(navigation::TileKeyOf(coord)) : nullptr;
    if (stack == nullptr || layer >= stack->Size() || !(*stack)[layer].surface) {
        return false;
    }

    (*stack)[layer].surface = SharedPtr<const navigation::NavTileSurface>();
    navigation::NavAttachedLevel* record = levelData_->levels.Find((*stack)[layer].owner);
    if (record != nullptr && !record->corruptSurfaceWarned) {
        record->corruptSurfaceWarned = true;
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} (agent {Agent}) has a damaged surface at "
                     "tile ({X}, {Y}); tiles like it keep their saved navmesh and do not follow "
                     "modifiers (rebuild the navigation data and save the level)",
                     record->asset, agent, coord.x, coord.y);
    }

    return true;
}

void NavigationWorldSubsystem::WarnLacksSurfaces(navigation::NavAttachedLevel& record) noexcept {
    if (!BuildsFromSurfaces() || record.cell || record.surfacelessAgents == 0 ||
        record.surfacelessWarned) {
        return;
    }

    record.surfacelessWarned = true;
    Log::Warning(navigation::LogNavigation,
                 "Navigation data of level {Level} has no tile surfaces (agent bits {Agents}); its "
                 "navmesh does not follow obstacles and modifiers that change at runtime. Rebuild "
                 "the navigation data of the level (RocksStrata <project> --run=build-navigation "
                 "--level=<path>) and save it",
                 record.asset, record.surfacelessAgents);
}

Result<void> NavigationWorldSubsystem::AppendDebugSurfaces(
    usize agent, navigation::NavDebugCollection& collection) const noexcept {
    const NavMesh& navMesh = navMeshes_[agent];
    collection.surfaceAgent = agent;
    collection.surfaceSerial = navMesh.BuildSerial();
    collection.surfaceVersion = navMesh.Version();
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Success();
    }

    const double width = static_cast<double>(state->plan.tileWidth);
    const double reach = navigation::DebugCollectionReach(collection.fillDistance);
    Result<void> added = Result<void>::Success();
    const auto add = [&](uint64 key, const navigation::NavTileSurface& surface) noexcept {
        const NavTileCoord coord = navigation::TileOfKey(key);
        const float corner[] = {static_cast<float>((coord.x + 0.5) * width), 0.0f,
                                static_cast<float>((coord.y + 0.5) * width)};
        const Vec3d center = navigation::FromRecastPoint(corner, state->origin);
        const double far = math::Max(math::Abs(center.x - collection.center.x),
                                     math::Abs(center.y - collection.center.y));
        if (!added || (reach != 0.0 && far > reach + width)) {
            return;
        }

        added = NavMeshBuilder::AppendSurfaceGround(navMesh, coord, surface, collection.geometry);
        // 손상된 표면은 다시 지을 때 알린다.
        if (!added && added.Error() == ErrorCode::CorruptData) {
            added = Result<void>::Success();
        }
    };
    const navigation::NavAgentLevelState* levels =
        levelData_ && agent < levelData_->agents.Size() ? &levelData_->agents[agent] : nullptr;
    state->surfaces.ForEach(
        [&](const uint64& key, const SharedPtr<const navigation::NavTileSurface>& held) noexcept {
            if (held && (levels == nullptr || levels->stacks.Find(key) == nullptr)) {
                add(key, *held);
            }
        });
    if (levels == nullptr) {
        return added;
    }

    levels->stacks.ForEach(
        [&](const uint64& key, const Array<navigation::NavTileLayer>& stack) noexcept {
            // 보이는 레벨의 바닥이다. 모두 막혀 있으면 맨 위다.
            const usize shown = math::Min(navigation::ShownLayerOf(stack), stack.Size() - 1);
            const SharedPtr<const navigation::NavTileSurface> surface =
                stack[shown].owner.IsNull()
                    ? NavMeshBuilder::TileSurface(navMesh, navigation::TileOfKey(key))
                    : stack[shown].surface;
            if (surface) {
                add(key, *surface);
            }
        });
    return added;
}

} // namespace rocks
