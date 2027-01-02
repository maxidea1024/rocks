// 지형 Polyte 메시의 수명(Docs/Design/Terrain 16.7절): Tick의 차례와 묶음 찾기. 상태 정하기와
// 메시는 TerrainPolyteSystemGroups.cpp다.
#include <AssetRuntime/AssetManager.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/Polyte/TerrainPolyteSystem.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/SceneComponent.generated.h>

#include "../TerrainLog.h"
#include "TerrainPolyteSystemState.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks {

namespace {

bool PolyteHandleBefore(ObjectHandle left, ObjectHandle right) noexcept {
    return left.slot != right.slot ? left.slot < right.slot : left.generation < right.generation;
}

bool PolyteCellBefore(IntVec2 left, IntVec2 right) noexcept {
    return left.y != right.y ? left.y < right.y : left.x < right.x;
}

// 파생 메시가 있는지 답하는 관리자다. 없는 메시를 다시 찾을 때를 정한다.
uint64 PolyteAssetSerial(World& world) noexcept {
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    const AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    return manager != nullptr ? manager->CompletedRefreshes() : 0;
}

// 지형 Actor의 지금 값을 읽는다. enablePolyte가 꺼졌으면 거짓이다.
Result<bool> ReadPolyteProxy(World& world, ObjectHandle proxy,
                             TerrainPolyteProxyInput& out) noexcept {
    out.proxy = proxy;
    ObjectHandle root;
    auto read = world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept -> Result<bool> {
        if (!value.enablePolyte) {
            return Result<bool>::Success(false);
        }

        root = value.SceneRootHandle();
        out.terrain = value.terrainGuid;
        out.actorLocation = value.ActorLocation();
        out.materialRevision = value.MaterialParameterRevision();
#if ROCKS_WITH_EDITOR_DATA
        auto settings = TerrainPolyteSettings::Decide(value, out.frame.scale);
        out.hasInvalidSettings = !settings;
        if (settings) {
            out.settings = settings.Value();
        }
#endif
        for (const TerrainPolyteGroup& group : value.polyteGroups) {
            const TerrainPolyteSavedGroup saved{group.level.asset, group.firstCell, group.settings,
                                                group.contentHash, group.isEmpty};
            if (auto added = out.saved.TryPushBack(saved); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        return Result<bool>::Success(true);
    });
    if (read && read.Value()) {
        auto mobility = world.With<SceneComponent>(
            root, [](SceneComponent& value) noexcept { return value.Mobility(); });
        out.isMovable = mobility && mobility.Value() == ComponentMobility::Movable;
    }

    return read;
}

} // namespace

TerrainPolyteSystem::TerrainPolyteSystem() noexcept = default;

TerrainPolyteSystem::~TerrainPolyteSystem() = default;

Result<void> TerrainPolyteSystem::Initialize() noexcept {
    auto made = UniquePtr<State>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    state_ = Move(made.Value());
    return Result<void>::Success();
}

void TerrainPolyteSystem::Deinitialize() noexcept {
    state_.Reset();
}

void TerrainPolyteSystem::Idle() noexcept {
    if (state_) {
        state_->isRunning = false;
        state_->needsVisit = true;
    }
}

bool TerrainPolyteSystem::HasPendingWork(World& world, uint64 inputSerial) const noexcept {
    return state_ && state_->isRunning &&
           (state_->needsVisit || state_->inputSerial != inputSerial || state_->hasPendingHashes ||
            state_->hasNewCustomPrimitiveData ||
            (state_->hasMissing && state_->assetSerial != PolyteAssetSerial(world)));
}

#if ROCKS_WITH_EDITOR_DATA
Result<TerrainPolyteSettings> TerrainPolyteSystem::DecideSettings(World& world,
                                                                  TerrainWorldSubsystem& terrains,
                                                                  ObjectHandle proxy) noexcept {
    using DecideResult = Result<TerrainPolyteSettings>;
    auto terrain = world.With<TerrainProxy>(
        proxy, [](const TerrainProxy& value) noexcept { return value.terrainGuid; });
    if (!terrain) {
        return DecideResult::Failure(terrain.Error());
    }

    const Optional<Transform> frame = FrameOf(terrains, terrain.Value());
    if (!frame.HasValue()) {
        return DecideResult::Failure(ErrorCode::NotFound);
    }

    return world.With<TerrainProxy>(proxy, [&](const TerrainProxy& value) noexcept {
        return TerrainPolyteSettings::Decide(value, frame->scale);
    });
}
#endif

Optional<Transform> TerrainPolyteSystem::FrameOf(TerrainWorldSubsystem& terrains,
                                                 const Guid& terrain) noexcept {
    TerrainInfo* info = terrains.FindMutableInfo(terrain);
    return info == nullptr ? Optional<Transform>() : terrains.FrameOf(*info);
}

void TerrainPolyteSystem::Tick(World& world, TerrainWorldSubsystem& terrains,
                               uint64 inputSerial) noexcept {
    const RenderTerrainScene* scene = world.GetRenderTerrainScene();
    if (!state_ || scene == nullptr) {
        return;
    }

    State& state = *state_;
    state.isRunning = true;
    const uint64 connection = scene->ConnectionSerial();
    const uint64 assets = PolyteAssetSerial(world);
    if (state.needsVisit || state.inputSerial != inputSerial ||
        state.connectionSerial != connection || (state.hasMissing && state.assetSerial != assets)) {
        // 훑는 동안 색인을 정리하면 번호가 다시 올라 다음 Tick에 또 본다.
        state.assetSerial = assets;
        state.inputSerial = inputSerial;
        state.connectionSerial = connection;
        state.needsVisit = false;
        state.Visit(world, terrains);
    }

#if ROCKS_WITH_EDITOR_DATA
    state.CheckHashes(world, terrains);
#endif
    state.SyncChangedCustomPrimitiveData(world);
}

TerrainPolyteGroupCounts TerrainPolyteSystem::Counts(World& world,
                                                     ObjectHandle proxy) const noexcept {
    TerrainPolyteGroupCounts counts;
    if (!state_) {
        return counts;
    }

    for (const UniquePtr<TerrainPolyteEntry>& entry : state_->entries) {
        if (!proxy.IsNull() && entry->proxy != proxy) {
            continue;
        }

        TerrainPolyteGroupState state = entry->state;
        if (state == TerrainPolyteGroupState::Loading) {
            (void)world.With<TerrainPolyteComponent>(
                entry->mesh, [&](const TerrainPolyteComponent& mesh) noexcept {
                    // 읽지 못했거나 Polyte 데이터가 없는 메시는 그릴 수 없다.
                    if (!mesh.IsMeshLoadPending()) {
                        state = mesh.HasLoadedMeshInfo() && mesh.LoadedMeshInfo().hasPolyte
                                    ? TerrainPolyteGroupState::Ready
                                    : TerrainPolyteGroupState::Missing;
                    }
                });
        }

        ++counts.groups[static_cast<usize>(state)];
    }

    return counts;
}

void TerrainPolyteSystem::ApplyMaterialParameter(World& world, ObjectHandle proxy,
                                                 const TerrainMaterialParameterValue& value,
                                                 uint64 previousRevision,
                                                 uint64 revision) noexcept {
    if (!state_) {
        return;
    }

    for (const UniquePtr<TerrainPolyteEntry>& entry : state_->entries) {
        if (entry->proxy != proxy || entry->mesh.IsNull()) {
            continue;
        }

        auto applied = world.With<TerrainPolyteComponent>(
            entry->mesh, [&](TerrainPolyteComponent& mesh) noexcept {
                return mesh.ApplyMaterialParameter(value, previousRevision, revision);
            });
        if (applied && applied.Value()) {
            entry->materialRevision = revision;
        } else {
            state_->needsVisit = true;
        }
    }
}

void TerrainPolyteSystem::State::PruneTerrains(World& world,
                                               TerrainWorldSubsystem& terrains) noexcept {
    // 정리가 색인에서 지형을 뺄 수 있으므로 뒤에서부터 본다.
    for (usize index = terrains.InfoCount(); index-- > 0;) {
        const TerrainInfo& info = terrains.InfoAt(index);
        // 이 기능을 쓰지 않는 지형에서는 component를 훑지 않는다.
        bool isWanted = false;
        for (const ObjectHandle proxy : info.Proxies()) {
            const auto enabled = world.With<TerrainProxy>(
                proxy, [](const TerrainProxy& value) noexcept { return value.enablePolyte; });
            isWanted = isWanted || !enabled || enabled.Value();
        }

        if (isWanted) {
            const Guid terrain = info.TerrainGuid();
            (void)terrains.PruneGone(terrain);
        }
    }
}

void TerrainPolyteSystem::State::Visit(World& world, TerrainWorldSubsystem& terrains) noexcept {
    ++visit;
    hasMissing = false;
    visitError = ErrorCode::None;
    // World API 밖에서 파괴된 객체는 빌릴 수 없고 색인의 번호도 그대로다. 훑기 전에 뺀다(색인이
    // 알리고, 번호가 올라 다음 Tick에 한 번 더 본다). 아래의 순회 중에는 색인이 바뀌지 않는다.
    PruneTerrains(world, terrains);
    for (usize index = 0; index < terrains.InfoCount(); ++index) {
        const TerrainInfo& info = terrains.InfoAt(index);
        auto seen = VisitTerrain(world, terrains, info);
        if (seen) {
            continue;
        }

        // 실패한 지형의 메시만 남겨 두고 다음 Tick에 다시 본다. 다른 지형은 그대로 정리한다.
        KeepUnvisited(world, info.TerrainGuid(), ObjectHandle{});
        NoteFailure(seen.Error());
    }

    DropUnvisited(world);
    if (visitError == ErrorCode::None) {
        isFailureReported = false;
        return;
    }

    needsVisit = true;
    ReportFailure(visitError);
}

void TerrainPolyteSystem::State::NoteFailure(ErrorCode error) noexcept {
    visitError = visitError == ErrorCode::None ? error : visitError;
}

Result<void> TerrainPolyteSystem::State::VisitTerrain(World& world, TerrainWorldSubsystem& terrains,
                                                      const TerrainInfo& info) noexcept {
    // 이 기능을 쓰지 않는 지형에서는 component를 훑지 않는다.
    Array<TerrainPolyteProxyInput> inputs(TerrainAllocator());
    Optional<Transform> frame;
    for (const ObjectHandle proxy : info.Proxies()) {
        if (!frame.HasValue()) {
            const auto enabled = world.With<TerrainProxy>(
                proxy, [](TerrainProxy& value) noexcept { return value.enablePolyte; });
            if (!enabled) {
                return Result<void>::Failure(enabled.Error());
            }

            if (!enabled.Value()) {
                continue;
            }

            // 지형 하나의 frame은 하나다. 없으면(root를 읽지 못함) 그릴 자리를 모른다.
            frame = FrameOf(terrains, info.TerrainGuid());
            if (!frame.HasValue() || !frame->IsValid()) {
                return Result<void>::Success();
            }
        }

        TerrainPolyteProxyInput input;
        input.frame = *frame;
        auto read = ReadPolyteProxy(world, proxy, input);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (read.Value()) {
            if (auto added = inputs.TryPushBack(Move(input)); !added) {
                return added;
            }
        }
    }

    if (inputs.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    Array<TerrainPolyteRow> rows(TerrainAllocator());
    if (auto reserved = rows.TryReserve(components.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> cell = info.ComponentKey(component);
        if (cell.HasValue()) {
            (void)rows.TryPushBack(TerrainPolyteRow{info.ComponentProxy(*cell), component, *cell});
        }
    }

    algo::Sort(rows.View(),
               [](const TerrainPolyteRow& left, const TerrainPolyteRow& right) noexcept {
                   return left.proxy != right.proxy ? PolyteHandleBefore(left.proxy, right.proxy)
                                                    : PolyteCellBefore(left.cell, right.cell);
               });

    for (const TerrainPolyteProxyInput& input : inputs) {
        RefreshHolder(world, input);
        // 실패는 그 지형 Actor의 것만 남긴다. 같은 지형에서 이 기능을 끈 Actor의 묶음은 지운다.
        if (auto seen = VisitProxy(world, info, input, rows.View()); !seen) {
            KeepUnvisited(world, input.terrain, input.proxy);
            NoteFailure(seen.Error());
        }
    }

    return Result<void>::Success();
}

void TerrainPolyteSystem::State::KeepUnvisited(World& world, const Guid& terrain,
                                               ObjectHandle proxy) noexcept {
    for (const UniquePtr<TerrainPolyteEntry>& item : entries) {
        TerrainPolyteEntry& entry = *item;
        const bool isWanted = entry.terrain == terrain && (proxy.IsNull() || entry.proxy == proxy);
        if (!isWanted || entry.visited == visit) {
            continue;
        }

        // 데이터가 바뀌었는지 보지 못했다. 옛 모양을 그리지 않는다.
        Unlink(world, entry);
        entry.connectionSerial = 0;
        entry.visited = visit;
        if (TerrainPolyteHolder* holder = holders.Find(entry.proxy)) {
            holder->visited = visit;
        }
    }
}

Result<void> TerrainPolyteSystem::State::VisitProxy(World& world, const TerrainInfo& info,
                                                    const TerrainPolyteProxyInput& input,
                                                    Span<const TerrainPolyteRow> rows) noexcept {
    const int32 quads = info.ComponentSizeQuads();
    Array<TerrainPolyteRow> own(TerrainAllocator());
    Array<IntVec2> sectionBases(TerrainAllocator());
    for (const TerrainPolyteRow& row : rows) {
        if (row.proxy != input.proxy) {
            continue;
        }

        if (auto added = own.TryPushBack(row); !added) {
            return added;
        }

        if (auto added = sectionBases.TryPushBack(IntVec2(row.cell.x * quads, row.cell.y * quads));
            !added) {
            return added;
        }
    }

    auto groups = TerrainPolyteGroups::Create(quads, sectionBases.View());
    if (!groups) {
        // int32 끝에 놓인 component는 묶을 수 없다. 메시 없이 heightmap으로 그린다.
        return groups.Error() == ErrorCode::InvalidArgument ? Result<void>::Success()
                                                            : Result<void>::Failure(groups.Error());
    }

    Array<ObjectHandle> members(TerrainAllocator());
    for (usize group = 0; group < groups.Value().Count(); ++group) {
        members.Clear();
        const Span<const int32> indices = groups.Value().Components(group);
        for (const int32 index : indices) {
            if (auto added = members.TryPushBack(own[static_cast<usize>(index)].component);
                !added) {
                return added;
            }
        }

        auto entry = FindOrAddEntry(input.proxy, groups.Value().Cell(group));
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        entry.Value()->visited = visit;
        entry.Value()->terrain = input.terrain;
        // 실패한 묶음만 heightmap으로 그린다. 다른 묶음은 그대로 본다.
        if (auto refreshed = RefreshEntry(world, info, input, members.View(),
                                          own[static_cast<usize>(indices[0])].cell, *entry.Value());
            !refreshed) {
            NoteFailure(refreshed.Error());
        }
    }

    return Result<void>::Success();
}

usize TerrainPolyteSystem::State::LowerBound(ObjectHandle proxy, IntVec2 cell) const noexcept {
    usize low = 0;
    usize high = entries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const TerrainPolyteEntry& entry = *entries[middle];
        const bool isBefore = entry.proxy != proxy ? PolyteHandleBefore(entry.proxy, proxy)
                                                   : PolyteCellBefore(entry.cell, cell);
        if (isBefore) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

Result<TerrainPolyteEntry*> TerrainPolyteSystem::State::FindOrAddEntry(ObjectHandle proxy,
                                                                       IntVec2 cell) noexcept {
    const usize at = LowerBound(proxy, cell);
    if (at < entries.Size() && entries[at]->proxy == proxy && entries[at]->cell == cell) {
        return Result<TerrainPolyteEntry*>::Success(entries[at].Get());
    }

    auto made = UniquePtr<TerrainPolyteEntry>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<TerrainPolyteEntry*>::Failure(made.Error());
    }

    TerrainPolyteEntry* entry = made.Value().Get();
    entry->proxy = proxy;
    entry->cell = cell;
    if (auto inserted = entries.TryInsert(Move(made.Value()), at); !inserted) {
        return Result<TerrainPolyteEntry*>::Failure(inserted.Error());
    }

    return Result<TerrainPolyteEntry*>::Success(entry);
}

void TerrainPolyteSystem::State::DropUnvisited(World& world) noexcept {
    usize kept = 0;
    for (usize index = 0; index < entries.Size(); ++index) {
        if (entries[index]->visited == visit) {
            if (kept != index) {
                entries[kept] = Move(entries[index]);
            }

            ++kept;
            continue;
        }

        DropMesh(world, *entries[index]);
    }

    // 줄이기는 실패하지 않는다.
    (void)entries.TryResize(kept);
    (void)holders.EraseIf([&](const ObjectHandle&, const TerrainPolyteHolder& holder) noexcept {
        if (holder.visited == visit) {
            return false;
        }

        if (!holder.actor.IsNull()) {
            // Level과 함께 이미 사라졌으면 할 일이 없다.
            (void)world.DestroyActor(holder.actor);
        }

        return true;
    });
}

void TerrainPolyteSystem::State::ReportFailure(ErrorCode error) noexcept {
    if (isFailureReported) {
        return;
    }

    isFailureReported = true;
    Log::Warning(terrain::LogTerrain,
                 "Terrain Polyte meshes could not be updated and will be tried again: {Error}",
                 ErrorCodeName(error));
}

} // namespace rocks
