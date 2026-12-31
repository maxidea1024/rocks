// agent를 하나씩 끄고 켜는 일이다(Docs/Design/Navigation 12.7.6절 NV12b1). 계속 켜져 있는 agent의
// navmesh, 대기 tile, 도는 job은 건드리지 않는다.
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDynamicState.h"
#include "NavEditorState.h"
#include "NavElementCollection.h"
#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavLevelLedger.h"
#include "NavLinkTable.h"
#include "NavMeshState.h"
#include "NavRebuildPolicy.h"
#include "NavTileJob.h"
#include "NavigationLog.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/WorldPhysicsSettings.h>
#include <World/Component.generated.h>

namespace rocks {

using navigation::BuildsOnBeginPlay;

void NavigationWorldSubsystem::SwitchNavigation(uint32 enabledAgents,
                                                NavRuntimeGeneration generation,
                                                ObjectHandle newMain) noexcept {
    // navmesh를 읽는 비동기 경로 작업을 먼저 멈춘다.
    StopAsyncQueries();
    // 새로 켠 agent도 색인과 고정 형상을 읽는다(13.3절).
    if (dynamic_ && dynamic_->index.IsActive()) {
        (void)ProcessPendingInstances(false);
    }

    const bool newMap = !newMain.IsNull();
    const bool overridden = playing_ && !newMap;
    const bool usedData = UsesLevelData(newMain);
    const uint32 before = enabledAgents_;
    uint32 kept = before & enabledAgents;
    // 형상을 따라가는 World가 플레이 중에 첫 주 Level을 받으면 비울 앞 맵이 없다. 새 Actor의 등록을
    // 따라가 짓는다.
    const bool follows = newMap && before != 0 && geometryBuilt_ && mapLevel_.IsNull() &&
                         generation == runtimeGeneration_ &&
                         generation == NavRuntimeGeneration::Dynamic;
    if (generation != runtimeGeneration_) {
        const bool attached = static_cast<bool>(levelData_);
        const bool activeTiles = activeTiles_;
        // 갱신을 멈추면 아직 담지 않은 바뀜을 잃는다. 막 올라온 레벨의 바닥도 그 가운데 있다.
        // 붙은 데이터는 형상으로 다시 지을 수 없으므로 남은 tile을 지금 짓고, 아니면 전체를 짓는다.
        bool rebuilds = activeTiles;
        if (overridden && dynamic_) {
            const bool bounds = dynamic_->boundsChanged || dynamic_->boundsRebuildScheduled;
            if (!usedData) {
                rebuilds = rebuilds || bounds || HasUnfinishedUpdates();
            } else if (!FinishUpdates()) {
                Log::Warning(navigation::LogNavigation,
                             "A navigation settings override stopped navmesh updates before every "
                             "change was applied; some navmesh tiles are out of date");
            }
        }

        if (Result<void> configured = ConfigureGeneration(*world_, generation); !configured) {
            // 다음에 다시 읽어 되풀이한다. 그때까지는 Static으로 짓는다.
            mapSettingsKnown_ = false;
            Log::Warning(navigation::LogNavigation,
                         "Navmesh generation of the map settings could not be set up ({Error}); "
                         "the navmesh does not follow world changes",
                         ErrorCodeName(configured.Error()));
        }

        // 두 방식이 모두 레벨 데이터를 붙이면 붙은 tile을 그대로 쓴다. 아니면 앞 방식의 tile 위에
        // 새 방식의 것이 쌓이지 않게 모두 비운다.
        if (!overridden && (!attached || !levelData_)) {
            kept = 0;
            built_ = false;
            geometryBuilt_ = false;
        }

        // 플레이 중에는 갱신만 멈추고 지금 tile을 둔다. invoker 둘레만 지었거나 담지 못한 바뀜이
        // 있으면 전체를 짓는다. 새 맵의 시작을 기다리는 동안에는 둘 tile이 없다.
        if (overridden && (rebuilds || startPending_)) {
            kept = 0;
        }

        // 형상으로 지은 navmesh가 덮는 레벨과, 이제 붙일 byte가 하나도 없는 World의 레벨이다.
        if (playing_ && !attached && levelData_ &&
            (geometryBuilt_ || !HoldsLevelData(enabledAgents))) {
            ForgetBuiltShares(kept);
        }

        // 새 상태는 아직 내려가지 않은 앞 맵의 레벨을 모른다.
        if (newMap && !attached && levelData_) {
            RetireEarlierLevels(newMain);
        }

        if (overridden && !attached && enabledAgents != 0 && MainLevelStreams()) {
            Log::Warning(navigation::LogNavigation,
                         "A navigation settings override stopped navmesh updates in a streamed "
                         "map; cells that load later get no navmesh");
        }
    }

    enabledAgents_ = enabledAgents;
    if (newMap && geometryBuilt_ && !mapLevel_.IsNull() && UsesLevelData()) {
        // 형상으로 지은 tile과 고정한 형상에는 앞 맵의 바닥도 들어 있다.
        kept = 0;
        DropFollowedElements();
    }

    for (usize i = 0; i < agents_.Size(); ++i) {
        if (((before & ~kept) >> i & 1u) != 0) {
            TurnAgentOff(i);
        }
    }

    ReselectAsyncAgents();
    if (!HasNavigation()) {
        DropNavigation();
        if (playing_ && before != 0) {
            LogNavigationOff();
        }

        // 기다리던 시작이 없어졌으면 그 때문에 쥐고 있던 byte를 놓는다.
        if (playing_ && !newMap) {
            ReleaseUnusedLevelBytes();
        }

        return;
    }

    // invoker 둘레만 짓던 World가 전체를 짓게 되었으면 알린다.
    if (!invokers_.IsEmpty()) {
        LogInvokerMode();
    }

    // 편집 World는 전체를 다시 짓는다. 아직 짓지 않았으면 처음 짓는 쪽에 맡긴다.
    if (!BuildsOnBeginPlay(world_->Kind())) {
        if (built_) {
            fullRebuildRequested_ = true;
            mapRebuildPending_ = true;
        }
#if ROCKS_WITH_EDITOR_DATA
        else if (editor_ && editor_->openedOff) {
            // navigation을 끈 채 연 맵을 이제 켰다.
            OpenWithoutStoredData();
        }
#endif

        return;
    }

    if (!UsesLevelData() && ((newMap && !follows) || startPending_)) {
        // 새 주 Level의 Actor는 아직 등록되지 않았다. 다음 Tick의 시작이 모두 짓는다.
        RestartNextTick();
        return;
    }

    // navigation이 없거나 데이터를 쓰지 않던 동안 들어온 레벨은 아직 세지 않았다.
    if (!usedData && !playing_) {
        MarkLevelsWithoutData();
    }

    const uint32 on = enabledAgents & ~kept;
    // navigation이 없던 World를 플레이 중에 켠다. 형상으로 짓는 World는 시작이 모두 짓는다.
    const bool stopped = dynamic_ && !dynamic_->index.IsActive();
    bool starts = playing_ && (before == 0 || !built_ || stopped);
    if (on != 0 && (!starts || UsesLevelData())) {
        TurnAgentsOn(on, newMain);
    }

    // 데이터를 쓰던 agent가 모두 꺼졌거나 켠 agent의 데이터를 붙이지 못했다. 이제 형상으로 짓는
    // World다(12.7.5절).
    starts = starts || (playing_ && !geometryBuilt_ && !UsesLevelData());

    // 아래에서 요청하는 전체 빌드까지 거두지 않게 먼저 한다.
    if (!usedData && UsesLevelData()) {
        OnLevelDataStarted();
    }

    if (starts) {
        // 꺼져 있던 동안 멈춘 색인도 여기서 다시 채운다.
        startPending_ = false;
        StartNavigation();
    }

    // 이제 막 따라가기 시작한 World는 계속 켜져 있던 agent의 tile도 그동안의 modifier를 모른다.
    if (const uint32 stale = stopped ? enabledAgents : on; playing_ && stale != 0) {
        RequeueStoredTiles(stale);
    }

    // 새 주 Level의 byte는 아직 붙이지 않았다. 붙인 뒤에 놓는다.
    if (playing_ && !newMap) {
        ReleaseUnusedLevelBytes();
    }
}

bool NavigationWorldSubsystem::HasUnfinishedUpdates() const noexcept {
    return !links_->pending.IsEmpty() || PendingTileCount() + RunningTileJobCount() != 0 ||
           (dynamic_ && (!dynamic_->dirtyAreas.IsEmpty() || !dynamic_->relevantPending.IsEmpty() ||
                         !dynamic_->instancePending.IsEmpty()));
}

bool NavigationWorldSubsystem::FinishUpdates() noexcept {
    // 한 번에 정한 수만 짓는 Tick의 길을 되풀이한다. 줄지 않으면 메모리가 모자란 것이므로 그만둔다.
    constexpr int StallLimit = 4;
    usize left = NumericLimits<usize>::Max();
    for (int stalled = 0; HasUnfinishedUpdates() && stalled < StallLimit;) {
        TickNavMeshes(TickContext{});
        WaitForTileJobs();
        const usize now = links_->pending.Size() + PendingTileCount() + RunningTileJobCount() +
                          dynamic_->dirtyAreas.Size() + dynamic_->relevantPending.Count() +
                          dynamic_->instancePending.Count();
        stalled = now < left ? 0 : stalled + 1;
        left = now;
    }

    return !HasUnfinishedUpdates() && !fullRebuildRequested_;
}

void NavigationWorldSubsystem::TurnAgentOff(usize agent) noexcept {
    navMeshes_[agent] = NavMesh();
    if (dynamic_) {
        // 도는 job은 기다리지 않는다. 거둘 때 결과를 버리고 짓는 중 표지를 지운다.
        for (UniquePtr<navigation::NavTileJob>& job : dynamic_->jobs) {
            if (job && job->agent == agent) {
                job->stale = true;
            }
        }

        navigation::NavPendingTiles& pending = dynamic_->pending[agent];
        pending.Clear();
        pending.active.Clear();
        pending.rebuiltUntil.Clear();
        pending.context = NavTileBuildContext();
    }

    if (!levelData_) {
        return;
    }

    navigation::NavLevelDataState& state = *levelData_;
    // 뺀 자리를 돌려준다. 없으면 목록의 크기다.
    auto dropPart = [&](navigation::NavAttachedLevel& record) noexcept {
        for (usize i = 0; i < record.parts.Size(); ++i) {
            if (record.parts[i].agent == agent) {
                (void)record.parts.TryRemoveAt(i);
                return i;
            }
        }

        return record.parts.Size();
    };
    auto dropSource = [&](Array<navigation::NavCellSource>& sources) noexcept {
        for (usize i = 0; i < sources.Size(); ++i) {
            if (sources[i].agent == agent) {
                (void)sources.TryRemoveAt(i);
                return i;
            }
        }

        return sources.Size();
    };
    state.levels.ForEach([&](const ObjectHandle&, navigation::NavAttachedLevel& record) noexcept {
        (void)dropPart(record);
    });

    // 줄에 남은 일에서도 빼고, 빠진 몫 뒤로 간 차례를 맞춘다.
    for (usize w = 0; w < state.cellWork.Size();) {
        navigation::NavCellWork& work = state.cellWork[w];
        const usize removed = work.detach ? dropPart(work.record) : dropSource(work.sources);
        if (removed < work.part) {
            --work.part;
        } else if (removed == work.part) {
            work.tile = 0;
            work.restoreFailed = false;
        }

        if (work.part < (work.detach ? work.record.parts.Size() : work.sources.Size())) {
            ++w;
            continue;
        }

        // 남은 일이 없다.
        const ObjectHandle level = work.level;
        const bool attach = !work.detach;
        (void)state.cellWork.TryRemoveAt(w);
        if (attach) {
            FinishCellAttach(level);
        }
    }

    state.agents[agent] = navigation::NavAgentLevelState();
}

void NavigationWorldSubsystem::SwitchMainMap(ObjectHandle main) noexcept {
    // 비동기 경로 작업은 navmesh를 읽는다.
    StopAsyncQueries();
    // 앞 맵의 값과 내려간 덮어쓰기를 버리고 새 맵의 값에서 다시 시작한다. 아직 적용하지 않은 것도
    // 남는 레벨의 것이면 등록된 목록에 있다.
    ReadMapValue();
    settingsValue_ = mapValue_;
    newOverrides_.Clear();
    for (const SettingsOverride& one : overrides_) {
        if (!LeavesWithEarlierMap(one.source)) {
            ApplyGameOverride(one);
        }
    }

    // 원점과 지문이 같은 앞 맵의 셀은 새 맵에 붙을 수 있으므로 먼저 떼고 잊는다.
    if (levelData_) {
        DropStreamedData(main);
        // 붙은 것이 하나도 없는 navmesh는 앞 맵의 원점을 쓴다. 새 맵의 데이터는 원점이 다를 수
        // 있다.
        for (usize i = 0; i < navMeshes_.Size(); ++i) {
            if (navMeshes_[i].IsValid() && IsLeftoverNavMesh(i)) {
                TurnAgentOff(i);
            }
        }

        RetireEarlierLevels(main);
    } else {
        ForgetStreamedLevels(main);
    }

    UseSettingsValue();
    SwitchNavigation(settingsValue_.agents, settingsValue_.generation, main);
    mapLevel_ = main;
}

bool NavigationWorldSubsystem::LeavesWithEarlierMap(ObjectHandle source) const noexcept {
    if (world_->IsPendingDestroy(source)) {
        return true;
    }

    Result<ObjectHandle> level = world_->GetActorLevel(source);
    if (!level) {
        return true;
    }

    Result<bool> leaving = world_->IsLevelPendingDestroy(level.Value());
    return !leaving || leaving.Value() || navigation::IsCellLevel(*world_, level.Value());
}

void NavigationWorldSubsystem::RestartNextTick() noexcept {
    for (usize i = 0; i < navMeshes_.Size(); ++i) {
        TurnAgentOff(i);
    }

    // 고정한 형상에도 앞 맵의 바닥이 들어 있다.
    DropFollowedElements();
    built_ = false;
    geometryBuilt_ = false;
    fullRebuildRequested_ = false;
    buildRetrying_ = false;
    startPending_ = true;
}

void NavigationWorldSubsystem::TurnAgentsOn(uint32 agents, ObjectHandle except) noexcept {
    // 형상이 아래, 레벨 데이터가 위다(처음부터 켜져 있던 agent와 같은 차례).
    if (geometryBuilt_) {
        BuildAgentsFromGeometry(agents);
    }

    AttachRecordedLevels(agents, except);
}

void NavigationWorldSubsystem::BuildAgentsFromGeometry(uint32 agents) noexcept {
    World& world = *world_;
    auto build = [&]() noexcept -> Result<void> {
        Array<Box<double>> bounds(NavigationAllocator());
        if (Result<void> collected = CollectNavBounds(world, bounds, RetiredLevels()); !collected) {
            return collected;
        }

        if (bounds.IsEmpty()) {
            return Result<void>::Success();
        }

        // 따라가지 않는 동안의 link 통지는 버렸다. 따라가면 표가 늘 맞고 대기 중인 통지가 있다.
        const bool follows = dynamic_ && dynamic_->index.IsActive();
        Array<ObjectHandle> components(NavigationAllocator());
        if (!activeTiles_ && !follows) {
            Result<void> listed = CollectNavComponentHandles(world, components, RetiredLevels());
            if (Result<void> linked = listed ? RefreshLinkTable(components.View()) : Move(listed);
                !linked) {
                return linked;
            }
        }

        bool retry = false;
        for (usize i = 0; i < agents_.Size(); ++i) {
            if (((agents >> i) & 1u) == 0) {
                continue;
            }

            // 활성 tile 모드는 tile 없는 navmesh로 시작한다. 다음 invoker 갱신이 대기에 넣는다.
            NavGeometry geometry;
            if (activeTiles_) {
                dynamic_->nextInvokerUpdate = dynamic_->worldTime;
            } else if (Result<void> collected = CollectAgentGeometry(i, geometry); !collected) {
                return collected;
            }

            (void)BuildAgentNavMesh(i, geometry, bounds.View(), retry);
        }

        return retry ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
    };
    Result<void> built = build();
    if (built) {
        return;
    }

    // 레벨 데이터가 붙은 World는 형상으로 전체를 다시 지을 수 없다(5.5절).
    if (UsesLevelData()) {
        Log::Warning(navigation::LogNavigation,
                     "Navmeshes of the agents that were turned on could not be built from level "
                     "geometry ({Error}); only areas with level navigation data have a navmesh",
                     ErrorCodeName(built.Error()));
        return;
    }

    RequestFullRebuild("agents turned on", built.Error());
}

Result<void> NavigationWorldSubsystem::CollectAgentGeometry(usize agent,
                                                            NavGeometry& geometry) noexcept {
    World& world = *world_;
    // 고정한 형상이 있으면 그것으로 짓는다. 계속 켜져 있던 agent, 나중에 다시 짓는 tile과 같은
    // 바닥이어야 한다(5.5절).
    const bool frozen = dynamic_ && dynamic_->index.IsActive() &&
                        dynamic_->frozenIndex.IsActive() && !dynamic_->geometryPending;
    Array<ObjectHandle> listed(NavigationAllocator());
    if (Result<void> found = frozen ? navigation::ListFollowedElements(*dynamic_, listed)
                                    : CollectNavComponentHandles(world, listed);
        !found) {
        return found;
    }

    // 이 agent의 데이터를 곧 위에 붙일 레벨은 뺀다. 넣으면 그 레벨이 내려간 뒤에도 바닥이 남는다.
    // 셀로 나눈 맵의 주 데이터를 붙이면 셀도 뺀다. 앞 맵에서 남은 레벨은 곧 내려간다.
    const uint32 bit = uint32{1} << agent;
    auto attaches = [&](const navigation::NavLedgerLevel& entry) noexcept {
        return levelData_ && entry.HasArea() && (entry.agents & bit) != 0 && !entry.bytes.IsEmpty();
    };
    bool streams = false;
    for (const navigation::NavLedgerLevel& entry : ledger_->levels) {
        streams = streams || (entry.data == navigation::NavLedgerData::Main && attaches(entry));
    }

    auto leavesOut = [&](ObjectHandle handle) noexcept {
        bool out = false;
        (void)world.With<Component>(handle, [&](Component& component) noexcept {
            const ObjectHandle level = LevelOfComponent(component);
            const navigation::NavLedgerLevel* entry = ledger_->Find(level);
            out = (entry != nullptr && attaches(*entry)) || IsRetiredLevel(level) ||
                  (streams && navigation::IsCellLevel(world, level));
        });
        return out;
    };
    Array<ObjectHandle> components(NavigationAllocator());
    HashSet<ObjectHandle> links(NavigationAllocator());
    if (!components.TryReserve(listed.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle handle : listed) {
        if (!leavesOut(handle)) {
            (void)components.TryPushBack(handle);
        }
    }

    for (const navigation::NavLinkEntry& entry : links_->entries) {
        if (leavesOut(entry.component) && !links.Add(entry.component)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const PhysicsSettings physics = WorldPhysicsSettings(world);
    if (Result<void> collected =
            frozen ? navigation::CollectListedElements(world, physics, areas_, *dynamic_,
                                                       components, collectWarnings_, geometry)
                   : CollectNavElements(world, physics, areas_, components.View(), geometry,
                                        &collectWarnings_);
        !collected) {
        return collected;
    }

    const navigation::NavLinkOverrides overrides{links, {}};
    return navigation::AppendTableLinks(*links_, nullptr, &overrides, geometry);
}

void NavigationWorldSubsystem::RequeueStoredTiles(uint32 agents) noexcept {
    // 형상으로만 지은 World는 켜면서 지은 navmesh가 이미 지금 modifier를 담았다.
    if (runtimeGeneration_ != NavRuntimeGeneration::DynamicModifiersOnly || !UsesLevelData() ||
        !dynamic_ || !dynamic_->index.IsActive()) {
        return;
    }

    // agent가 꺼져 있던 동안의 바뀜은 적지 않았다. 셀로 나눈 맵은 아직 올라오지 않은 좌표도 모두
    // 바뀐 것으로 본다.
    bool stored = true;
    for (usize i = 0; i < agents_.Size(); ++i) {
        if (((agents >> i) & 1u) == 0 || !StreamsCells(i)) {
            continue;
        }

        navigation::NavStreamedAgent& streamed = levelData_->agents[i].streamed;
        stored = stored && streamed.changed.Reserve(streamed.coords.Count()).IsOk();
        if (stored) {
            streamed.coords.ForEach([&](uint64 key) noexcept { (void)streamed.changed.Add(key); });
        }
    }

    if (!stored || !RequeueKeptTiles(~static_cast<uint64>(agents))) {
        RequestFullRebuild("tiles of the agents turned on", ErrorCode::OutOfMemory);
    }
}

void NavigationWorldSubsystem::StartNavigation() noexcept {
    // 레벨 데이터가 붙어 있으면 형상으로 짓지 않는다(5.2절 ND20 — navmesh는 붙은 tile이다).
    if (UsesLevelData()) {
        built_ = true;
        WarnWaitingLevels();
        Log::Info(navigation::LogNavigation,
                  "Navmesh uses the navigation data of {Count} levels; it is not built from level "
                  "geometry",
                  levelData_->levels.Count());
        // DynamicModifiersOnly는 modifier를 따라가도록 색인을 형상 없이 채운다(5.5절 NV5d — 실패는
        // 다음 Tick 대체가 다시 채운다).
        if (dynamic_) {
            if (Result<void> filled = FillModifierIndex(); !filled) {
                RequestFullRebuild("nav element index", filled.Error());
            }
        }

        return;
    }

    if (levelData_) {
        WarnPackageLevelsWithoutData();
    }

    if (Result<void> built = Rebuild(); !built) {
        RetryOnNextTick("at BeginPlay", built.Error());
    }
}

} // namespace rocks
