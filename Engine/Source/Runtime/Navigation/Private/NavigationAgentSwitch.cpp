// agent를 하나씩 끄고 켜는 일이다(Docs/Design/Navigation 12.7.6절 NV12b1). 계속 켜져 있는 agent의
// navmesh, 대기 tile, 도는 job은 건드리지 않는다.
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDynamicState.h"
#include "NavElementCollection.h"
#include "NavLevelDataState.h"
#include "NavLevelLedger.h"
#include "NavLinkTable.h"
#include "NavMeshState.h"
#include "NavRebuildPolicy.h"
#include "NavTileJob.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/WorldPhysicsSettings.h>

namespace rocks {

using navigation::BuildsOnBeginPlay;

void NavigationWorldSubsystem::SwitchNavigation(uint32 enabledAgents,
                                                NavRuntimeGeneration generation) noexcept {
    // navmesh를 읽는 비동기 경로 작업을 먼저 멈춘다.
    StopAsyncQueries();
    const bool usedData = UsesLevelData();
    const uint32 before = enabledAgents_;
    uint32 kept = before & enabledAgents;
    if (generation != runtimeGeneration_) {
        const bool attached = static_cast<bool>(levelData_);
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
        if (!attached || !levelData_) {
            kept = 0;
            built_ = false;
            geometryBuilt_ = false;
        }
    }

    enabledAgents_ = enabledAgents;
    for (usize i = 0; i < agents_.Size(); ++i) {
        if (((before & ~kept) >> i & 1u) != 0) {
            TurnAgentOff(i);
        }
    }

    ReselectAsyncAgents();
    if (!HasNavigation()) {
        DropNavigation();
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

        return;
    }

    // navigation이 없거나 데이터를 쓰지 않던 동안 들어온 레벨은 아직 세지 않았다.
    if (!usedData && !playing_) {
        MarkLevelsWithoutData();
    }

    if ((enabledAgents & ~kept) != 0) {
        TurnAgentsOn(enabledAgents & ~kept);
    }

    if (!usedData && UsesLevelData()) {
        OnLevelDataStarted();
    }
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

void NavigationWorldSubsystem::TurnAgentsOn(uint32 agents) noexcept {
    // 형상이 아래, 레벨 데이터가 위다(처음부터 켜져 있던 agent와 같은 차례).
    if (geometryBuilt_) {
        BuildAgentsFromGeometry(agents);
    }

    AttachRecordedLevels(agents);
    if (playing_) {
        RequeueStoredTiles(agents);
        ReleaseUnusedLevelBytes();
    }
}

void NavigationWorldSubsystem::BuildAgentsFromGeometry(uint32 agents) noexcept {
    World& world = *world_;
    auto build = [&]() noexcept -> Result<void> {
        Array<Box<double>> bounds(NavigationAllocator());
        if (Result<void> collected = CollectNavBounds(world, bounds); !collected) {
            return collected;
        }

        if (bounds.IsEmpty()) {
            return Result<void>::Success();
        }

        // 활성 tile 모드는 tile 없는 navmesh로 시작한다. 다음 invoker 갱신이 대기에 넣는다.
        NavGeometry geometry;
        if (!activeTiles_) {
            Array<ObjectHandle> components(NavigationAllocator());
            if (Result<void> listed = CollectNavComponentHandles(world, components); !listed) {
                return listed;
            }

            // Static은 link 통지를 받지 않는다. 다른 방식은 표가 늘 맞고 대기 중인 통지가 있다.
            if (!dynamic_) {
                if (Result<void> linked = RefreshLinkTable(components.View()); !linked) {
                    return linked;
                }
            }

            if (Result<void> collected =
                    CollectNavElements(world, WorldPhysicsSettings(world), areas_,
                                       components.View(), geometry, &collectWarnings_);
                !collected) {
                return collected;
            }

            if (Result<void> linked =
                    navigation::AppendTableLinks(*links_, nullptr, nullptr, geometry);
                !linked) {
                return linked;
            }
        } else {
            dynamic_->nextInvokerUpdate = dynamic_->worldTime;
        }

        bool retry = false;
        for (usize i = 0; i < agents_.Size(); ++i) {
            if (((agents >> i) & 1u) != 0) {
                (void)BuildAgentNavMesh(i, geometry, bounds.View(), retry);
            }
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

void NavigationWorldSubsystem::RequeueStoredTiles(uint32 agents) noexcept {
    if (runtimeGeneration_ != NavRuntimeGeneration::DynamicModifiersOnly || !levelData_ ||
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
