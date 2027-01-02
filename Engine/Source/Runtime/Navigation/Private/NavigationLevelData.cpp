// 레벨 navigation 데이터 붙이기·떼기(Docs/Design/Navigation 5.4·5.5절 NV5a2 — 쌓기, 자리 키우기,
// 미상주 좌표, 시작 빌드 규칙의 Warning).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavBuildLimits.h"
#include "NavDynamicState.h"
#include "NavEditorState.h"
#include "NavLayeredExport.h"
#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavLevelLedger.h"
#include "NavMeshState.h"
#include "NavRebuildPolicy.h"
#include "NavigationLog.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/AssetId.h>
#include <Physics/WorldPhysicsSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

using navigation::AgentNamed;
using navigation::BuildsOnBeginPlay;
using navigation::HasTileAt;
using navigation::IsCellLevel;
using navigation::LevelAssetOf;
using navigation::WithAgentName;

bool NavigationWorldSubsystem::LevelDataAttached() const noexcept {
    return levelData_ && !levelData_->levels.IsEmpty();
}

void NavigationWorldSubsystem::OnLevelAdopted(ObjectHandle level) noexcept {
    // 편입이 끝나 그 레벨 smart link 등록이 끝났다(6.11절 ND48). 셀 tile의 link는 주인이 아직
    // 올라오지 않은 다른 셀에 있을 수 있어 보지 않는다(8.6절).
    if (world_ != nullptr && !IsCellLevel(*world_, level)) {
        WarnUnregisteredLevelLinks(level);
    }

    // 편입 창을 닫는다(5.5절 NV5d — 그 뒤 BeginPlay·게임 갱신의 바뀜은 실행 중 바뀜이다).
    if (dynamic_) {
        // 고정할 인스턴스 메시는 BeginPlay가 바꾸기 전의 형상을 쓴다(13.3절).
        if (dynamic_->index.IsActive()) {
            (void)ProcessPendingInstances(true);
        }

        (void)dynamic_->adoptingLevels.Erase(level);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 맵 설정과 덮어쓰기 Actor가 이제 다 있다(15.4절).
    if (editor_ && !level.IsNull() && level == editor_->storedLevel) {
        OpenStoredNavigation(level);
    }
#endif
}

bool NavigationWorldSubsystem::DataModeCaptured(usize agent) const noexcept {
    return levelData_ && agent < levelData_->agents.Size() && levelData_->agents[agent].captured;
}

bool NavigationWorldSubsystem::AnyAgentCaptured() const noexcept {
    for (usize agent = 0; levelData_ && agent < levelData_->agents.Size(); ++agent) {
        if (levelData_->agents[agent].captured) {
            return true;
        }
    }

    return false;
}

bool NavigationWorldSubsystem::LevelHasData(ObjectHandle level) const noexcept {
    const navigation::NavLedgerLevel* entry = levelData_ ? ledger_->Find(level) : nullptr;
    return entry != nullptr && entry->HasArea();
}

bool NavigationWorldSubsystem::TileLive(usize agent, NavTileCoord coord) const noexcept {
    if (!DataModeCaptured(agent)) {
        return true;
    }

    const navigation::NavAgentLevelState& agentState = levelData_->agents[agent];
    const uint64 key = navigation::TileKeyOf(coord);
    if (const Array<navigation::NavTileLayer>* layers = agentState.stacks.Find(key)) {
        // 내려가는 셀의 형상은 이미 빠졌으므로, 곧 뗄 tile을 다시 지으면 떼기 전에 구멍이 난다.
        // 기록이 없는 주인은 떼기만 남은 셀이다(8.6.1절).
        const ObjectHandle owner = (*layers)[layers->Size() - 1].owner;
        return owner.IsNull() || levelData_->levels.Contains(owner);
    }

    // 아직 올라오지 않은 셀의 tile 자리다. 경계는 맵 전체라 경계만으로는 가릴 수 없다(8.6절).
    if (agentState.streamed.coords.Contains(key) && IsTileUnloaded(agent, coord)) {
        return false;
    }

    // 경계는 base와 붙은 레벨 상자의 합이다(RefreshLevelBounds). 저장 때 tile이 없던(빈) 좌표도
    // 그 안이면 다시 짓는다(리뷰 M-2 — 막던 modifier를 치우면 바닥이 생긴다).
    const NavMesh::State* state =
        agent < navMeshes_.Size() ? NavMeshInternal::StateOf(navMeshes_[agent]) : nullptr;
    return state != nullptr &&
           navigation::InBoundsTiles(state->bounds.View(), state->origin,
                                     static_cast<double>(state->plan.tileWidth), coord);
}

bool NavigationWorldSubsystem::TileTopOwnedBy(usize agent, NavTileCoord coord,
                                              ObjectHandle level) const noexcept {
    if (!levelData_ || agent >= levelData_->agents.Size()) {
        return false;
    }

    const Array<navigation::NavTileLayer>* layers =
        levelData_->agents[agent].stacks.Find(navigation::TileKeyOf(coord));
    if (layers == nullptr) {
        return false;
    }

    const usize shown = navigation::ShownLayerOf(*layers);
    return shown < layers->Size() && (*layers)[shown].owner == level;
}

usize NavigationWorldSubsystem::AttachedLevelCount() const noexcept {
    return levelData_ ? levelData_->levels.Count() : 0;
}

bool NavigationWorldSubsystem::IsTileUnloaded(usize agent, NavTileCoord coord) const noexcept {
    const NavMesh::State* state =
        agent < navMeshes_.Size() ? NavMeshInternal::StateOf(navMeshes_[agent]) : nullptr;
    return state != nullptr && state->unloadedTiles.Contains(navigation::TileKeyOf(coord));
}

Result<uint32> NavigationWorldSubsystem::ExportLevelData(ObjectHandle level,
                                                         Span<const ObjectHandle> excludedActors,
                                                         Array<uint8>& out) noexcept {
    out.Clear();
    if (world_ == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    // 막 고친 맵 설정으로 내보낸다(12.5절 — Tick의 기다림을 건너뛴다).
    ApplyMapSettings();
    if (!HasNavigation()) {
        return Result<uint32>::Success(0);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 경계 volume이 없는 World에는 저장할 navmesh가 없다(15.6절). 옛 데이터를 남기면 게임이 그것을
    // 붙인다. 지은 적이 없거나 다시 짓기를 기다려도 같다.
    if (editor_) {
        Array<Box<double>> bounds(NavigationAllocator());
        if (Result<void> collected = CollectNavBounds(*world_, bounds); !collected) {
            return Result<uint32>::Failure(collected.Error());
        }

        if (bounds.IsEmpty()) {
            return Result<uint32>::Success(0);
        }
    }
#endif

    // 이 세션에서 지은(또는 데이터를 붙인) navmesh만 내보낸다(5.2절 ND15).
    if (!built_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 덜 온 형상이나 앞의 맵 설정으로 저장본을 바꾸지 않는다. 편집 World는 여기서 막고 짓지
    // 않는다(15.6절).
    if (editor_ && (editor_->opening || mapRebuildPending_ || editor_->staleSettings)) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }
#endif

    if (mapRebuildPending_) {
        if (Result<void> rebuilt = Rebuild(); !rebuilt) {
            return Result<uint32>::Failure(rebuilt.Error());
        }
    }

    // 빼고 다시 지으려면 색인이 모든 요소를 따라가야 한다(8.8절).
    if (!excludedActors.IsEmpty()) {
        if (!dynamic_ || runtimeGeneration_ != NavRuntimeGeneration::Dynamic) {
            return Result<uint32>::Failure(ErrorCode::Unsupported);
        }

        if (!dynamic_->index.IsActive()) {
            return Result<uint32>::Failure(ErrorCode::NotReady);
        }

#if ROCKS_WITH_EDITOR_DATA
        // 빼고 다시 짓는 tile의 link를 모른다.
        if (editor_ && editor_->linksMissing) {
            return Result<uint32>::Failure(ErrorCode::NotReady);
        }
#endif

        // 색인으로 고르기 전에 대기 중인 인스턴스 메시를 넣는다(13.3절).
        if (!ProcessPendingInstances(false)) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<Box<double>> boxes(NavigationAllocator());
    if (Result<void> collected = CollectLevelNavBounds(*world_, level, boxes); !collected) {
        return Result<uint32>::Failure(collected.Error());
    }

    // 경계 volume이 없는 레벨도 agent마다 상자 0으로 쓴다(걷는 영역 없음 표지 — 5.4절).
    NamePool* names = world_->Objects().Names();
    navigation::NavExcludedElements excluded;
    if (!excludedActors.IsEmpty()) {
        if (Result<void> found = navigation::FindExcludedElements(*world_, dynamic_->index, *links_,
                                                                  excludedActors, excluded);
            !found) {
            return Result<uint32>::Failure(found.Error());
        }

        // 남는 링크의 끝점이 뺄 Actor 위에 있으면 데이터에 없는 바닥을 가리킨다.
        if (Result<void> projected = navigation::ProjectKeptLinks(
                *world_, areas_, LinkBoundsHeight(), *links_, excludedActors, excluded);
            !projected) {
            return Result<uint32>::Failure(projected.Error());
        }
    }

    const PhysicsSettings physics = WorldPhysicsSettings(*world_);
    NavLevelDataWriter writer;
    Array<NavTileCoord> rebuilt(NavigationAllocator());
    uint32 pending = 0;
    bool written = false;
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        if (!IsAgentEnabled(agent)) {
            continue;
        }

        const NavMesh& navMesh = navMeshes_[agent];
        if (!navMesh.IsValid()) {
            Log::Warning(navigation::LogNavigation,
                         "Supported agent {Agent} has no navmesh; its navigation data of level "
                         "{Level} is not saved",
                         agent, LevelAssetOf(*world_, level));
            continue;
        }

        // 뺄 요소가 닿는 좌표만 그 요소 없이 다시 짓는다. navMesh는 그대로다.
        rebuilt.Clear();
        NavMesh without;
        if (Result<void> listed =
                navigation::ListExcludedTiles(navMesh, boxes.View(), excluded, rebuilt);
            !listed) {
            return Result<uint32>::Failure(listed.Error());
        }

        if (!rebuilt.IsEmpty()) {
            const navigation::NavTileInputs inputs{*world_,         physics, areas_,
                                                   dynamic_->index, *links_, collectWarnings_};
            Result<NavMesh> made =
                navigation::BuildTilesWithout(inputs, navMesh, rebuilt.View(), excluded);
            if (!made) {
                return Result<uint32>::Failure(made.Error());
            }

            without = Move(made.Value());
        }

        // 표면 없이 지은 navmesh는 표면 없이 쓴다. BuildStatus가 낡았다고 알린다(14.4절).
        const bool withSurfaces = StoresSurfaces() && NavMeshBuilder::KeepsSurfaces(navMesh);
        Result<void> added = Result<void>::Success();
        Result<void> named =
            WithAgentName(agentNames_, agents_[agent].name, [&](StringView text) noexcept {
                added = rebuilt.IsEmpty()
                            ? writer.AddAgent(navMesh, text, boxes.View(), names, withSurfaces)
                            : writer.AddAgentReplacing(navMesh, without, rebuilt.View(), text,
                                                       boxes.View(), names, withSurfaces);
            });
        if (!named) {
            return Result<uint32>::Failure(named.Error());
        }

        if (!added) {
            return Result<uint32>::Failure(added.Error());
        }

        written = true;
        Result<uint32> unfinished = CountUnfinishedTiles(agent, boxes.View(), rebuilt.View());
        if (!unfinished) {
            return unfinished;
        }

        pending += unfinished.Value();
    }

    if (!written) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    Result<Array<uint8>> bytes = writer.Finish();
    if (!bytes) {
        return Result<uint32>::Failure(bytes.Error());
    }

    if (!out.TryAppend(bytes.Value().View())) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(pending);
}

Result<uint32>
NavigationWorldSubsystem::CountUnfinishedTiles(usize agent, Span<const Box<double>> boxes,
                                               Span<const NavTileCoord> rebuilt) const noexcept {
    const NavMesh& navMesh = navMeshes_[agent];
    bool replacing = false;
#if ROCKS_WITH_EDITOR_DATA
    // 옆에 짓는 navmesh가 이 navmesh를 통째로 바꾼다. 대기 좌표는 옆의 것이다.
    replacing = editor_ && editor_->agents[agent].atSide;
#endif
    const double tileWidth = static_cast<double>(NavMeshInternal::StateOf(navMesh)->plan.tileWidth);
    Array<NavTileCoord> coords(NavigationAllocator());
    for (const Box<double>& box : boxes) {
        const navigation::NavBoundsTiles range =
            navigation::TilesOf(box, navMesh.Origin(), tileWidth);
        for (double y = range.firstY; y <= range.lastY; y += 1.0) {
            for (double x = range.firstX; x <= range.lastX; x += 1.0) {
                if (!coords.TryPushBack(
                        NavTileCoord{static_cast<int32>(x), static_cast<int32>(y)})) {
                    return Result<uint32>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    algo::Sort(coords.View(), &navigation::TileCoordBefore);
    uint32 count = 0;
    for (usize i = 0; i < coords.Size(); ++i) {
        const bool repeated = i > 0 && !navigation::TileCoordBefore(coords[i - 1], coords[i]);
        if (repeated || algo::BinarySearch(rebuilt, coords[i], &navigation::TileCoordBefore) !=
                            algo::NotFound) {
            continue;
        }

        const bool unfinished =
            replacing || IsTilePending(agent, coords[i]) || IsTileBuilding(agent, coords[i]);
        count += unfinished ? 1u : 0u;
    }

    return Result<uint32>::Success(count);
}

void NavigationWorldSubsystem::OnLevelAdopting(ObjectHandle level,
                                               LevelNavigationData& data) noexcept {
    if (world_ == nullptr) {
        return;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 World는 주 Level의 저장본을 되살린다. 아직 어느 agent를 쓸지 모르므로 편입이 끝날 때까지
    // 갖고 있는다(15.4절).
    if (editor_ && level == world_->MainLevel()) {
        editor_->Forget();
        editor_->stored = Move(data);
        editor_->storedLevel = level;
        return;
    }
#endif

    // 주 Level의 데이터가 새 유효 WorldSettings의 알림보다 먼저 올 수 있다(12.5절).
    // 장부는 navigation이 없는 동안의 레벨도 적는다(12.7.5절).
    const Span<const uint8> bytes = data.Bytes();
    bool recorded = false;
    bool usedData = false;
    const bool newMap =
        playing_ && BuildsOnBeginPlay(world_->Kind()) && level == world_->MainLevel();
    if (newMap) {
        // 새 맵이 데이터를 쓰는지 알고 바꾸도록 먼저 적는다(12.7.7절).
        recorded = RecordLevel(level, data);
        SwitchMainMap(level);
        usedData = UsesLevelData(level);
    } else if (BuildsOnBeginPlay(world_->Kind())) {
        ApplyMapSettings();
        usedData = UsesLevelData();
        recorded = RecordLevel(level, data);
        if (level == world_->MainLevel()) {
            mapLevel_ = level;
        }
    }

    if (BuildsOnBeginPlay(world_->Kind())) {
        if (!levelData_ || !HasNavigation()) {
            // 앞 맵의 데이터를 뗄 것이 없으므로 장부만 바꾼다.
            if (level == world_->MainLevel()) {
                ForgetStreamedLevels(level);
            }

            if (recorded) {
                ReleaseUnusedBytes(*ledger_->Find(level));
            }
        }
    }

    if (!HasNavigation()) {
        return;
    }

    AttachAdoptedLevel(level, bytes, recorded, usedData, newMap);
    if (newMap) {
        if (levelData_ && !startPending_ && !UsesLevelData()) {
            // 데이터가 있었지만 붙이지 못했다.
            RestartNextTick();
        }

        ReleaseUnusedLevelBytes();
    }
}

void NavigationWorldSubsystem::AttachAdoptedLevel(ObjectHandle level, Span<const uint8> bytes,
                                                  bool recorded, bool usedData,
                                                  bool newMap) noexcept {
    // 붙이기는 Tick 밖에서 navmesh를 바꾸므로 비동기 경로 작업을 먼저 멈춘다(6.5절 ND31).
    StopAsyncQueries();

    // 편입 창(5.5절 NV5d): 이 레벨 Actor(배치 펼침 포함)의 통지는 OnLevelAdopted(없으면 다음
    // Tick)까지 편입 통지다.
    if (dynamic_ && runtimeGeneration_ == NavRuntimeGeneration::DynamicModifiersOnly &&
        !dynamic_->adoptingLevels.Add(level)) {
        Log::Warning(navigation::LogNavigation,
                     "Adopted level {Level} could not be recorded (OutOfMemory); its modifiers "
                     "rebuild its data tiles and its geometry is left out of rebuilt tiles",
                     LevelAssetOf(*world_, level));
    }

    // Static·DynamicModifiersOnly Game·Tryout World만 붙인다(5.2절 ND19 — 활성 tile 모드 제외).
    if (!levelData_) {
        if (bytes.IsEmpty()) {
            return;
        }

        Log::Debug(navigation::LogNavigation,
                   "Navigation data of level {Level} is not used: only Static and "
                   "DynamicModifiersOnly game worlds without invoker tiles attach level "
                   "navigation data",
                   LevelAssetOf(*world_, level));
        return;
    }

    // 셀의 데이터는 주 Level이 붙인 navmesh에 얹는다. 데이터가 없는 셀은 tile이 없는 셀이라 알리지
    // 않는다(8.2절 ND67).
    if (IsCellLevel(*world_, level)) {
        if (recorded && !bytes.IsEmpty()) {
            AttachCell(level, bytes, enabledAgents_);
        }

        return;
    }

    // 옮긴 레벨(Docs/Design/Prefab 16.42절 T6): 저장 tile은 레벨 좌표의 축 정렬 격자라 레벨
    // Transform으로 옮겨 붙일 수 없다. 붙이지 않고 알린 뒤 쓸 데이터가 없는 레벨로 다룬다(UE는
    // 그대로 붙여 원래 자리에 길이 생긴다 — 조용한 오동작이라 따르지 않는다).
    const bool moved = !bytes.IsEmpty() && navigation::IsMovedLevel(*world_, level);
    if (moved) {
        Log::Warning(navigation::LogNavigation,
                     "Level {Level} was adopted with a level transform; its saved navigation "
                     "tiles are in the level's own coordinates and were not attached; generate "
                     "navigation at runtime for moved levels",
                     LevelAssetOf(*world_, level));
    }

    const LevelAttach attached =
        bytes.IsEmpty() || moved || !recorded ? LevelAttach::Unusable : AttachLevel(level, bytes);
    navigation::NavLedgerLevel* const entry = ledger_->Find(level);
    // 걷는 영역이 없는 레벨은 붙일 것도 알릴 것도 없다(데이터 모드에도 들지 않는다).
    if (attached == LevelAttach::NoArea) {
        return;
    }

    if (attached == LevelAttach::Attached) {
        ReleaseUnusedBytes(*entry);
        // 새 맵이면 바꿀 때 했다.
        if (!usedData && !newMap) {
            OnLevelDataStarted();
        }

        return;
    }

    // 이 레벨의 Actor가 곧 그 agent를 켤 수 있다. 그때까지 알리지 않는다(12.7.5절).
    if (attached == LevelAttach::Kept) {
        entry->waiting = true;
        return;
    }

    ForgetLevelData(level);

    // 쓸 데이터가 없는 레벨이다(5.2절 ND20). 데이터가 붙어 있으면 바로 알린다. 첫 빌드 뒤면
    // Static은 다시 짓지 않으므로 패키지 레벨만 알린다(코드로 만든 레벨은 저장 데이터가 없다). 그
    // 전이면 기억한다(데이터가 먼저 붙으면 그때 알리고, 형상 빌드면 잊는다).
    if (usedData || entry == nullptr) {
        WarnLevelWithoutData(level);
    } else if (!newMap && (built_ || geometryBuilt_)) {
        if (!LevelAssetOf(*world_, level).IsNull()) {
            WarnLevelWithoutData(level);
        }
    } else {
        entry->waiting = true;
    }
}

void NavigationWorldSubsystem::OnLevelRemoving(ObjectHandle level) noexcept {
    // 떼기는 Tick 밖에서 navmesh를 바꾸므로 비동기 경로 작업을 먼저 멈춘다(6.5절 ND31).
    StopAsyncQueries();
    // 내리는 레벨의 고정 형상은 바로 뺀다(5.5절 NV5d — Unregistered를 기다리지 않는다).
    if (dynamic_) {
        DropFrozenLevel(level);
    }

    if (levelData_) {
        DetachRecordedLevel(level);
    }

    // 줄에 남은 붙이기가 장부의 byte를 보므로 뗀 뒤에 지운다.
    if (ledger_) {
        ledger_->Erase(level);
    }
}

void NavigationWorldSubsystem::DetachRecordedLevel(ObjectHandle level) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    // 줄에 남은 붙이기는 버린다(8.6.1절 — 붙인 몫은 기록에 있다).
    for (usize i = 0; i < state.cellWork.Size(); ++i) {
        if (!state.cellWork[i].detach && state.cellWork[i].level == level) {
            (void)state.cellWork.TryRemoveAt(i);
            break;
        }
    }

    navigation::NavAttachedLevel* found = state.levels.Find(level);
    if (found == nullptr) {
        return;
    }

    // 기록을 먼저 빼서 경계 다시 셈이 이 레벨을 보지 않게 한다.
    navigation::NavAttachedLevel record = Move(*found);
    (void)state.levels.Erase(level);
    if (record.cell) {
        QueueCellDetach(level, Move(record));
        return;
    }

    DetachLevel(level, record);
}

NavigationWorldSubsystem::LevelAttach
NavigationWorldSubsystem::AttachLevel(ObjectHandle level, Span<const uint8> data) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    const AssetId asset = LevelAssetOf(*world_, level);
    if (state.levels.Contains(level)) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} is already attached; the second attach is "
                     "ignored",
                     asset);
        return LevelAttach::Attached;
    }

    Result<NavLevelData> opened = NavLevelData::Open(data);
    if (!opened) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be opened ({Error}); rebuild the "
                     "level's navigation data",
                     asset, ErrorCodeName(opened.Error()));
        return LevelAttach::Unusable;
    }

    // 셀로 나눈 데이터는 주 Level만 가진다(셀 Level은 AttachCell이 받는다).
    const NavLevelDataKind kind = opened.Value().Kind();
    if (kind == NavLevelDataKind::Cell) {
        Log::Warning(navigation::LogNavigation,
                     "Level {Level} has the navigation data of a streaming cell but was not "
                     "adopted as a cell; the data is dropped",
                     asset);
        return LevelAttach::Unusable;
    }

    if (kind == NavLevelDataKind::Main && level != world_->MainLevel()) {
        Log::Warning(navigation::LogNavigation,
                     "Level {Level} has navigation data of a streamed map but is not the main "
                     "level of the world; the data is dropped",
                     asset);
        return LevelAttach::Unusable;
    }

    if (kind == NavLevelDataKind::Main) {
        DropStreamedData(level);
    }

    const Span<const NavLevelAgent> agentData = opened.Value().Agents();
    if (navigation::HasNoArea(agentData)) {
        return LevelAttach::NoArea;
    }

    Array<usize> matched(NavigationAllocator());
    if (!MatchLevelAgents(level, agentData, matched)) {
        return LevelAttach::Unusable;
    }

    // 기록 자리를 먼저 잡아 tile을 붙인 뒤에는 기록이 실패하지 않게 한다.
    navigation::NavAttachedLevel record;
    record.asset = asset;
    if (!state.levels.Reserve(state.levels.Count() + 1) ||
        !record.parts.TryReserve(agentData.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be attached (OutOfMemory)", asset);
        return LevelAttach::Unusable;
    }

    navigation::NavLedgerLevel& entry = *ledger_->Find(level);
    bool off = false;
    for (usize k = 0; k < agentData.Size(); ++k) {
        const usize agent = matched[k];
        if (agentData[k].boxes.IsEmpty()) {
            continue;
        }

        if (agent == agents_.Size()) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} has agent '{Agent}' that is not a "
                         "supported agent; its data is skipped",
                         asset, agentData[k].name);
            continue;
        }

        if (!IsAgentEnabled(agent)) {
            Log::Debug(navigation::LogNavigation,
                       "Navigation data of level {Level} for agent '{Agent}' is not used: the map "
                       "settings turn the agent off",
                       asset, agentData[k].name);
            off = true;
            continue;
        }

        if (!AttachMatchedAgent(level, kind, agentData[k], agent, entry.order, record)) {
            entry.agents &= ~(uint32{1} << agent);
        }
    }

    if (record.parts.IsEmpty()) {
        // 켜진 agent의 몫을 붙이지 못했어도 꺼진 agent의 몫은 남긴다(12.7.5절).
        return off ? LevelAttach::Kept : LevelAttach::Unusable;
    }

    // 데이터에 없는 지원 agent는 그 레벨 영역에 navmesh가 없다(조용한 구멍을 두지 않는다). 데이터에
    // 있었지만 버린 agent는 위에서 이미 알렸다.
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        bool inData = false;
        for (const usize one : matched) {
            inData = inData || one == agent;
        }

        if (!inData && IsAgentEnabled(agent)) {
            WarnLevelLacksAgent(level, agent, false);
        }
    }

    if (!state.levels.Insert(level, Move(record))) {
        // 자리를 잡았으므로 오지 않는다. 오면 붙인 tile을 되돌린다(record는 그대로다).
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be recorded; detaching it", asset);
        DetachLevel(level, record);
        return LevelAttach::Unusable;
    }

    if (kind == NavLevelDataKind::Main) {
        ForgetEarlierMap(level);
    }

    return LevelAttach::Attached;
}

bool NavigationWorldSubsystem::AttachMatchedAgent(ObjectHandle level, NavLevelDataKind kind,
                                                  const NavLevelAgent& data, usize agent,
                                                  uint64 order,
                                                  navigation::NavAttachedLevel& record) noexcept {
    const AssetId asset = LevelAssetOf(*world_, level);
    Result<ContentHash> fingerprint = NavBuildFingerprint(
        agents_[agent].agent, agents_[agent].generation, areas_, world_->Objects().Names());
    if (!fingerprint) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation settings fingerprint of agent {Agent} could not be computed "
                     "({Error}); the navigation data of level {Level} for it is skipped",
                     agent, ErrorCodeName(fingerprint.Error()), asset);
        return false;
    }

    if (!(fingerprint.Value() == data.fingerprint)) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} (agent {Agent}) was built with different "
                     "navigation settings; rebuild the level's navigation data",
                     asset, agent);
        return false;
    }

    navigation::NavLevelAgentPart part;
    part.order = order;
    // 짓는 중 job 결과가 붙일 tile을 덮지 않게 한다(5.5절 NV5d 붙이기 세대).
    BumpAttachStamp(agent);
    return AttachLevelAgent(level, kind, data, agent, part) &&
           record.parts.TryPushBack(Move(part)).IsOk();
}

bool NavigationWorldSubsystem::MatchLevelAgents(ObjectHandle level, Span<const NavLevelAgent> data,
                                                Array<usize>& matched) noexcept {
    // 이름을 모두 먼저 맞춰 붙이기 도중에는 실패로 빠지지 않게 한다.
    const AssetId asset = LevelAssetOf(*world_, level);
    if (!matched.TryResize(data.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be attached (OutOfMemory)", asset);
        return false;
    }

    for (usize k = 0; k < data.Size(); ++k) {
        matched[k] = agents_.Size();
        for (usize i = 0; i < agents_.Size(); ++i) {
            Result<bool> named = AgentNamed(agentNames_, agents_[i].name, data[k].name);
            if (!named) {
                Log::Warning(navigation::LogNavigation,
                             "Navigation data of level {Level}: supported agent names could not "
                             "be read ({Error}); the level has no navigation data",
                             asset, ErrorCodeName(named.Error()));
                return false;
            }

            if (named.Value()) {
                matched[k] = i;
                break;
            }
        }
    }

    return true;
}

bool NavigationWorldSubsystem::AttachLevelAgent(ObjectHandle level, NavLevelDataKind kind,
                                                const NavLevelAgent& data, usize agent,
                                                navigation::NavLevelAgentPart& part) noexcept {
    navigation::NavAgentLevelState& agentState = levelData_->agents[agent];
    const AssetId asset = LevelAssetOf(*world_, level);
    NavMesh& navMesh = navMeshes_[agent];
    // navmesh가 없으면 데이터만 있는 navmesh를 만든다(5.5절 붙이기 3 — 원점은 데이터 원점, 자리는
    // tile 수 × 여유 배수). 셀로 나눈 맵은 앞 맵이 남긴 빈 navmesh도 버리고 자기 원점으로 만든다
    // (8.2절 ND65).
    const bool streams = kind == NavLevelDataKind::Main;
    const bool created = !navMesh.IsValid() || (streams && IsLeftoverNavMesh(agent));
    if (created) {
        const uint64 tileCount =
            streams ? math::Min(static_cast<uint64>(data.streamed.Size()),
                                navigation::NavStreamingInitialTiles)
                    : static_cast<uint64>(data.tiles.Size()) * navigation::NavTilePoolHeadroom;
        const uint64 wanted = math::Max<uint64>(uint64{1}, tileCount);
        Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
            data, agents_[agent].agent, agents_[agent].generation, areas_,
            static_cast<uint32>(math::Min(wanted, navigation::NavMaxTiles)),
            static_cast<uint32>(agent));
        if (!made) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh for the navigation data of level {Level} (agent {Agent}) could "
                         "not be created ({Error}); the data is dropped",
                         asset, agent, ErrorCodeName(made.Error()));
            return false;
        }

        navMesh = Move(made.Value());
        // 앞 navmesh의 좌표와 문맥은 새 navmesh에 맞지 않는다.
        if (dynamic_ && agent < dynamic_->pending.Size()) {
            dynamic_->pending[agent].Clear();
            dynamic_->pending[agent].context = NavTileBuildContext();
        }

        agentState.captured = true;
        agentState.hasBase = false;
        agentState.baseBounds.Clear();
    } else if (!agentState.captured) {
        // 형상 빌드 navmesh에 처음 붙인다: 그 경계·높이를 base로 뜬다.
        const NavMesh::State* built = NavMeshInternal::StateOf(navMesh);
        agentState.baseBounds.Clear();
        if (!agentState.baseBounds.TryAppend(built->bounds.View())) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}) could not be attached "
                         "(OutOfMemory)",
                         asset, agent);
            return false;
        }

        agentState.baseMinHeight = built->plan.minHeight;
        agentState.baseMaxHeight = built->plan.maxHeight;
        agentState.hasBase = true;
        agentState.captured = true;
    }

    // 만든 navmesh는 실패하면 버린다(쌓기·기록이 없는 빈 navmesh로 되돌린다).
    auto drop = [&]() noexcept {
        if (created) {
            navMesh = NavMesh();
            agentState.captured = false;
        }

        return false;
    };

    if (!NavMeshBuilder::CheckLevelOrigin(navMesh, data)) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} (agent {Agent}) cannot be moved to the "
                     "navmesh origin (the origins differ by a non-grid offset or by more than the "
                     "navmesh range); the data is dropped",
                     asset, agent);
        return drop();
    }

    Array<NavTileData> tiles(NavigationAllocator());
    if (!MakeLevelTiles(level, data, agent, tiles)) {
        return drop();
    }

    NavMesh::State* meshState = NavMeshInternal::MutableStateOf(navMesh);
    HashSet<uint64> streamed(NavigationAllocator());
    if (!part.tiles.TryReserve(data.tiles.Size()) || !part.boxes.TryAppend(data.boxes.View()) ||
        !streamed.Reserve(data.streamed.Size()) ||
        !meshState->unloadedTiles.Reserve(meshState->unloadedTiles.Count() +
                                          data.streamed.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} (agent {Agent}) could not be attached "
                     "(OutOfMemory)",
                     asset, agent);
        return drop();
    }

    for (const NavTileCoord source : data.streamed) {
        Result<NavTileCoord> coord = NavMeshBuilder::LevelTileCoord(navMesh, data, source);
        if (!coord) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}) lists a tile that "
                         "cannot be placed on the navmesh ({Error}); the data is dropped",
                         asset, agent, ErrorCodeName(coord.Error()));
            return drop();
        }

        (void)streamed.Add(navigation::TileKeyOf(coord.Value()));
    }

    // 데이터 높이는 데이터 원점 기준이므로 navmesh 원점 기준으로 옮긴다.
    const double shift = data.origin.z - navMesh.Origin().z;
    part.agent = agent;
    part.minHeight = static_cast<float>(static_cast<double>(data.minHeight) + shift);
    part.maxHeight = static_cast<float>(static_cast<double>(data.maxHeight) + shift);
    if (Result<void> bounded = RefreshLevelBounds(agent, &part); !bounded) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} (agent {Agent}) bounds do not fit the "
                     "navmesh ({Error}); the data is dropped",
                     asset, agent, ErrorCodeName(bounded.Error()));
        return drop();
    }

    usize attachable = 0;
    if (!GrowForLevelTiles(level, agent, tiles.View(), 0, attachable)) {
        (void)RefreshLevelBounds(agent, nullptr);
        return drop();
    }

    (void)StackLevelTiles(level, agent, Span<NavTileData>(tiles.Data(), attachable), tiles.Size(),
                          part);
    if (streams) {
        // 셀이 올라올 때까지 미상주다. 형상이나 다른 레벨의 tile이 이미 있는 좌표는 그대로 쓴다.
        streamed.ForEach([&](uint64 key) noexcept {
            if (!HasTileAt(navMesh, navigation::TileOfKey(key))) {
                (void)meshState->unloadedTiles.Add(key);
            }
        });
        agentState.streamed.level = level;
        agentState.streamed.fingerprint = data.fingerprint;
        agentState.streamed.origin = data.origin;
        agentState.streamed.tileWidth = data.tileWidth;
        agentState.streamed.coords = Move(streamed);
    }

    return true;
}

bool NavigationWorldSubsystem::MakeLevelTiles(ObjectHandle level, const NavLevelAgent& data,
                                              usize agent, Array<NavTileData>& tiles) noexcept {
    // 붙일 tile을 모두 먼저 옮겨 만든다(그동안 byte 두 벌 — 5.5절 비용).
    const NavMesh& navMesh = navMeshes_[agent];
    const AssetId asset = LevelAssetOf(*world_, level);
    if (!tiles.TryReserve(data.tiles.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} (agent {Agent}) could not be attached "
                     "(OutOfMemory)",
                     asset, agent);
        return false;
    }

    for (usize i = 0; i < data.tiles.Size(); ++i) {
        Result<NavTileData> tile = NavMeshBuilder::LevelTile(navMesh, data, i);
        if (!tile) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}) has a tile that cannot "
                         "be placed on the navmesh ({Error} — farther than {Limit} cm from the "
                         "navmesh origin or out of memory); the data is dropped",
                         asset, agent, ErrorCodeName(tile.Error()),
                         navigation::NavMaxRecastCoordinate);
            return false;
        }

        (void)tiles.TryPushBack(Move(tile.Value()));
    }

    return true;
}

bool NavigationWorldSubsystem::GrowForLevelTiles(ObjectHandle level, usize agent,
                                                 Span<const NavTileData> tiles, usize rest,
                                                 usize& attachable) noexcept {
    // 자리가 모자라면 두 배로 키운다(5.5절 — 실패하면 지금 navmesh 그대로). 상한을 넘는 tile은
    // 버린다.
    NavMesh& navMesh = navMeshes_[agent];
    const AssetId asset = LevelAssetOf(*world_, level);
    uint64 added = 0;
    for (const NavTileData& tile : tiles) {
        // 표면만 있는 좌표는 자리를 쓰지 않는다.
        added += tile.IsEmpty() || HasTileAt(navMesh, tile.Coord()) ? 0u : 1u;
    }

    const uint64 needed = uint64{navMesh.TileCount()} + added;
    const uint64 pool = navMesh.TilePoolSize();
    attachable = tiles.Size();
    if (needed > pool) {
        const uint64 grown = math::Min(math::Max(pool * 2u, needed), navigation::NavMaxTiles);
        if (Result<void> resized =
                NavMeshBuilder::ResizeTilePool(navMesh, static_cast<uint32>(grown));
            !resized) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tile pool could not grow to {Tiles} tiles for the navigation "
                         "data of level {Level} (agent {Agent}): {Error}; the data is dropped",
                         grown, asset, agent, ErrorCodeName(resized.Error()));
            return false;
        }

        if (needed > grown) {
            const uint64 dropped = needed - grown;
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}) exceeds the navmesh "
                         "tile limit {Limit}; {Dropped} tiles are dropped",
                         asset, agent, navigation::NavMaxTiles, dropped + rest);
            attachable =
                tiles.Size() - static_cast<usize>(math::Min<uint64>(dropped, tiles.Size()));
        }
    }

    return true;
}

bool NavigationWorldSubsystem::StackLevelTiles(ObjectHandle level, usize agent,
                                               Span<NavTileData> tiles, usize total,
                                               navigation::NavLevelAgentPart& part) noexcept {
    // 좌표마다 쌓는다(5.2절 ND21 — 앞 tile은 떼어 아래 항목으로 둔다).
    navigation::NavAgentLevelState& agentState = levelData_->agents[agent];
    NavMesh& navMesh = navMeshes_[agent];
    const AssetId asset = LevelAssetOf(*world_, level);
    for (usize i = 0; i < tiles.Size(); ++i) {
        const NavTileCoord coord = tiles[i].Coord();
        const uint64 key = navigation::TileKeyOf(coord);
        auto stack = agentState.stacks.FindOrAddWith(key, []() noexcept {
            return Result<Array<navigation::NavTileLayer>>::Success(
                Array<navigation::NavTileLayer>(NavigationAllocator()));
        });
        if (!stack || !stack.Value().value->TryReserve(stack.Value().value->Size() + 2)) {
            if (stack && stack.Value().value->IsEmpty()) {
                (void)agentState.stacks.Erase(key);
            }

            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}): {Attached} of {Total} "
                         "tiles attached (OutOfMemory)",
                         asset, agent, part.tiles.Size(), total);
            return false;
        }

        Array<navigation::NavTileLayer>& layers = *stack.Value().value;
        // 처음 얹는 좌표면 지금 tile이 맨 아래 항목이다. 실행 중에 통째로 비운 좌표도 남긴다. 위
        // 레벨을 뗄 때 되돌려 다시 지을 좌표다.
        const bool exists = HasTileAt(navMesh, coord);
        if (layers.IsEmpty() &&
            (exists || (agentState.hasBase &&
                        navigation::InBoundsTiles(
                            agentState.baseBounds.View(), navMesh.Origin(),
                            static_cast<double>(NavMeshInternal::StateOf(navMesh)->plan.tileWidth),
                            coord)))) {
            navigation::NavTileLayer base;
            base.shown = exists;
            (void)layers.TryPushBack(Move(base));
        }

        // 여러 Tick에 나눠 붙는 셀보다 나중에 편입한 레벨이 먼저 붙었으면 그 아래에 둔다. 한 번에
        // 붙인 것과 같은 tile이 보인다(8.6.1절).
        usize at = layers.Size();
        while (at > 0 && layers[at - 1].order > part.order) {
            --at;
        }

        const usize shown = navigation::ShownLayerOf(layers);
        const bool covered = shown < layers.Size() && shown >= at;
        navigation::NavTileLayer layer;
        layer.owner = level;
        layer.order = part.order;
        layer.surface = NavMeshBuilder::TakeSurface(tiles[i]);
        // 저장할 때 비어 있던 좌표는 아래 레벨의 바닥을 가리지 않는다(ND118).
        layer.shown = !covered && !tiles[i].IsEmpty();
        if (!layer.shown) {
            layer.tile = Move(tiles[i]);
        } else if (Result<void> placed = ShowLevelTile(agent, layers, shown, tiles[i]); !placed) {
            if (layers.IsEmpty() || (layers.Size() == 1 && layers[0].owner.IsNull())) {
                (void)agentState.stacks.Erase(key);
            }

            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}): {Attached} of {Total} "
                         "tiles attached ({Error})",
                         asset, agent, part.tiles.Size(), total, ErrorCodeName(placed.Error()));
            return false;
        }

        (void)layers.TryInsert(Move(layer), at);
        (void)part.tiles.TryPushBack(key);
        if (covered) {
            continue;
        }

        (void)NavMeshInternal::MutableStateOf(navMesh)->unloadedTiles.Erase(key);
        // 저장한 tile은 실행 중 바뀜을 담지 않는다. 다시 짓는다(8.7.2절 규칙 4).
        if (IsTileChanged(agent, coord)) {
            QueueRestoredTile(agent, coord);
        }
    }

    return true;
}

Result<void> NavigationWorldSubsystem::ShowLevelTile(usize agent,
                                                     Array<navigation::NavTileLayer>& layers,
                                                     usize shown, NavTileData& tile) noexcept {
    NavMesh& navMesh = navMeshes_[agent];
    const NavTileCoord coord = tile.Coord();
    Result<NavTileData> taken = NavMeshBuilder::TakeTile(navMesh, coord);
    if (!taken) {
        return Result<void>::Failure(taken.Error());
    }

    NavTileData one[] = {Move(tile)};
    Result<void> placed = NavMeshBuilder::CommitTiles(navMesh, one);
    if (placed) {
        if (shown < layers.Size()) {
            layers[shown].tile = Move(taken.Value());
            layers[shown].shown = false;
        }
    } else if (shown < layers.Size()) {
        // 떼어 낸 tile을 되돌린다(같은 빌드 번호라 붙는다).
        NavTileData back[] = {Move(taken.Value())};
        if (Result<void> restored = NavMeshBuilder::CommitTiles(navMesh, back); !restored) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tile ({X}, {Y}) of agent {Agent} could not be restored after a "
                         "failed attach ({Error}); the tile is missing",
                         coord.x, coord.y, agent, ErrorCodeName(restored.Error()));
            layers[shown].shown = false;
        }
    }

    // 붙인 tile의 smart link를 표와 맞춘다. 보관 byte는 옛 칠하기를 담는다(6.11절 ND48).
    PaintCustomLinks(agent, Span<const NavTileCoord>(&coord, 1), false);
    return placed;
}

bool NavigationWorldSubsystem::DetachLevelTiles(ObjectHandle level, bool cell,
                                                const navigation::NavLevelAgentPart& part,
                                                usize first, usize count) noexcept {
    navigation::NavAgentLevelState& agentState = levelData_->agents[part.agent];
    NavMesh& navMesh = navMeshes_[part.agent];
    // 붙인 tile이 있었으므로 navmesh 상태가 있다(없으면 되돌리지 못한 것으로 알린다).
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    bool restored = true;
    for (usize i = first; i < first + count; ++i) {
        const uint64 key = part.tiles[i];
        Array<navigation::NavTileLayer>* layers = agentState.stacks.Find(key);
        if (layers == nullptr) {
            continue;
        }

        usize at = layers->Size();
        for (usize j = layers->Size(); j > 0; --j) {
            if ((*layers)[j - 1].owner == level) {
                at = j - 1;
                break;
            }
        }

        if (at == layers->Size()) {
            continue;
        }

        const NavTileCoord coord = navigation::TileOfKey(key);
        if (cell && (*layers)[at].shown) {
            DiscardTileJob(part.agent, coord);
        }

        // 주 맵이 이미 내려간 셀의 좌표는 기다려도 오지 않으므로 미상주로 두지 않는다.
        const bool returns = !cell || agentState.streamed.coords.Contains(key);
        const bool wasShown = (*layers)[at].shown;
        (void)layers->TryRemoveAt(at);
        if (layers->IsEmpty()) {
            if (!NavMeshBuilder::RemoveTile(navMesh, coord)) {
                restored = false;
            }

            (void)agentState.stacks.Erase(key);
            if (state == nullptr || (returns && !state->unloadedTiles.Add(key))) {
                restored = false;
            }

            // 떼는 동안 걸러 낸 바뀜이 있었을 수 있다. 남은 레벨이 저장할 때 비어 있던 좌표도 그
            // 뒤 막은 것이 사라졌을 수 있다. 경계 밖이면 짓기 직전에 빠진다.
            if (!returns || (!cell && !levelData_->levels.IsEmpty())) {
                QueueRestoredTile(part.agent, coord);
            }

            continue;
        }

        // 보이던 항목이면 남은 것 가운데 비지 않은 맨 위 tile을 다시 붙인다(14.5절).
        if (wasShown) {
            usize next = layers->Size();
            while (next > 0 && (*layers)[next - 1].tile.IsEmpty()) {
                --next;
            }

            bool replaced = false;
            if (next == 0) {
                replaced = NavMeshBuilder::RemoveTile(navMesh, coord).IsOk();
            } else {
                // commit이 지금 tile을 바꾼다.
                NavTileData back[] = {Move((*layers)[next - 1].tile)};
                replaced = NavMeshBuilder::CommitTiles(navMesh, back).IsOk();
                (*layers)[next - 1].shown = replaced;
            }

            if (!replaced) {
                (void)NavMeshBuilder::RemoveTile(navMesh, coord);
                (void)agentState.stacks.Erase(key);
                if (state != nullptr && returns) {
                    (void)state->unloadedTiles.Add(key);
                }

                restored = false;
                continue;
            }

            // 보관 byte는 옛 칠하기를 담는다(6.11절 ND48).
            PaintCustomLinks(part.agent, Span<const NavTileCoord>(&coord, 1), false);
        }

        // 저장 당시 tile이라 그 뒤 modifier 바뀜을 다시 짓는다(5.5절 NV5d). 보이는 항목이 없으면
        // 떼는 레벨의 modifier가 막고 있었을 수 있다.
        if (wasShown || navigation::ShownLayerOf(*layers) == layers->Size()) {
            QueueRestoredTile(part.agent, coord);
        }

        // 형상 빌드 tile 하나만 남으면 쌓기가 필요 없다.
        if (layers->Size() == 1 && (*layers)[0].owner.IsNull()) {
            (void)agentState.stacks.Erase(key);
        }
    }

    return restored;
}

void NavigationWorldSubsystem::WarnDetachIncomplete(const navigation::NavAttachedLevel& record,
                                                    usize agent) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Detaching the navigation data of level {Level} (agent {Agent}) could not "
                 "restore every covered tile or record it as unloaded",
                 record.asset, agent);
}

void NavigationWorldSubsystem::DetachLevel(ObjectHandle level,
                                           navigation::NavAttachedLevel& record) noexcept {
    for (navigation::NavLevelAgentPart& part : record.parts) {
        // 셀은 자기 좌표의 job만 버린다. 셀이 계속 오르내려도 다른 tile이 끝까지 지어지게 하려는
        // 것이다(8.6절).
        if (!record.cell) {
            BumpAttachStamp(part.agent);
        }

        if (!DetachLevelTiles(level, record.cell, part, 0, part.tiles.Size())) {
            WarnDetachIncomplete(record, part.agent);
        }

        // 셀은 경계에 보탠 것이 없다.
        if (record.cell) {
            continue;
        }

        navigation::NavAgentLevelState& agentState = levelData_->agents[part.agent];
        NavMesh::State* state = NavMeshInternal::MutableStateOf(navMeshes_[part.agent]);
        // 주 데이터가 내려가면 목록의 좌표를 더 기다리지 않는다(8.6절).
        const bool main = agentState.streamed.level == level;
        if (main) {
            agentState.streamed.coords.ForEach([&](uint64 key) noexcept {
                if (state != nullptr) {
                    (void)state->unloadedTiles.Erase(key);
                }
            });
            agentState.streamed = navigation::NavStreamedAgent();
        }

        if (Result<void> bounded = RefreshLevelBounds(part.agent, nullptr); !bounded) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh bounds of agent {Agent} could not shrink after level {Level} "
                         "was removed ({Error})",
                         part.agent, record.asset, ErrorCodeName(bounded.Error()));
            continue;
        }

        DropTilesLeftOutside(part, !main);
    }
}

void NavigationWorldSubsystem::DropTilesLeftOutside(const navigation::NavLevelAgentPart& part,
                                                    bool returns) noexcept {
    // 저장 때 빈 좌표를 다시 지어 생긴 tile은 쌓기 밖이다(5.5절 NV5d 재확인 M-A). 뗀 레벨 상자
    // 안에서 쌓기에도 줄어든 경계에도 없는 좌표의 tile은 지운다. 다시 올 수 있는 레벨이면 미상주로
    // 두고, 내려간 주 맵이면 두지 않는다(8.6절). 상자가 맵 전체일 수 있으므로 좌표가 아니라 있는
    // tile을 훑는다.
    NavMesh& navMesh = navMeshes_[part.agent];
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr || part.boxes.IsEmpty()) {
        return;
    }

    const navigation::NavAgentLevelState& agentState = levelData_->agents[part.agent];
    const double width = static_cast<double>(state->plan.tileWidth);
    usize failed = 0;
    const dtNavMesh& mesh = *state->mesh;
    for (int slot = 0; slot < mesh.getMaxTiles(); ++slot) {
        const dtMeshTile* tile = mesh.getTile(slot);
        if (tile == nullptr || tile->header == nullptr) {
            continue;
        }

        const NavTileCoord coord{tile->header->x, tile->header->y};
        const uint64 key = navigation::TileKeyOf(coord);
        if (agentState.stacks.Find(key) != nullptr ||
            !navigation::InBoundsTiles(part.boxes.View(), state->origin, width, coord) ||
            navigation::InBoundsTiles(state->bounds.View(), state->origin, width, coord)) {
            continue;
        }

        if (!NavMeshBuilder::RemoveTile(navMesh, coord) ||
            (returns && !state->unloadedTiles.Add(key))) {
            ++failed;
        }
    }

    if (failed != 0) {
        Log::Warning(navigation::LogNavigation,
                     "{Count} rebuilt navmesh tiles of agent {Agent} outside the remaining level "
                     "bounds could not be removed or recorded as unloaded",
                     failed, part.agent);
    }
}

Result<void>
NavigationWorldSubsystem::RefreshLevelBounds(usize agent,
                                             const navigation::NavLevelAgentPart* extra) noexcept {
    const navigation::NavAgentLevelState& agentState = levelData_->agents[agent];
    NavMesh& navMesh = navMeshes_[agent];
    Array<Box<double>> boxes(NavigationAllocator());
    float minHeight = NumericLimits<float>::Max();
    float maxHeight = NumericLimits<float>::Lowest();
    bool stored = true;
    auto add = [&](Span<const Box<double>> more, float low, float high) noexcept {
        stored = stored && boxes.TryAppend(more).IsOk();
        minHeight = math::Min(minHeight, low);
        maxHeight = math::Max(maxHeight, high);
    };
    if (agentState.hasBase) {
        add(agentState.baseBounds.View(), agentState.baseMinHeight, agentState.baseMaxHeight);
    }

    levelData_->levels.ForEach(
        [&](const ObjectHandle&, const navigation::NavAttachedLevel& record) noexcept {
            // 셀은 상자도 높이도 없다(경계는 주 데이터가 정한다).
            if (record.cell) {
                return;
            }

            for (const navigation::NavLevelAgentPart& part : record.parts) {
                if (part.agent == agent) {
                    add(part.boxes.View(), part.minHeight, part.maxHeight);
                }
            }
        });
    if (extra != nullptr) {
        add(extra->boxes.View(), extra->minHeight, extra->maxHeight);
    }

    if (!stored) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 기여가 없으면(모두 떨어짐) 지금 높이 범위를 둔다.
    if (minHeight > maxHeight) {
        const NavMesh::State* current = NavMeshInternal::StateOf(navMesh);
        minHeight = current->plan.minHeight;
        maxHeight = current->plan.maxHeight;
    }

    return NavMeshBuilder::SetLevelBounds(navMesh, boxes.View(), minHeight, maxHeight);
}

void NavigationWorldSubsystem::WarnLevelWithoutData(ObjectHandle level) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Level {Level} has no usable navigation data; its area has no navmesh (save the "
                 "level in the editor to store its navigation data)",
                 LevelAssetOf(*world_, level));
}

void NavigationWorldSubsystem::WarnPackageLevelsWithoutData() noexcept {
    bool packaged = false;
    World& world = *world_;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        Result<AssetId> asset = world.GetLevelAsset(level);
        // 셀의 데이터는 주 Level이 대표한다.
        const navigation::NavLedgerLevel* entry = ledger_->Find(level);
        const bool empty = entry != nullptr && entry->data == navigation::NavLedgerData::NoArea;
        packaged =
            packaged || (asset && !asset.Value().IsNull() && !IsCellLevel(world, level) && !empty);
    });
    // 셀을 스트리밍하는 맵은 형상으로 지어도 지금 올라온 셀에만 tile이 생긴다(8.2절 ND67).
    if (packaged && MainLevelStreams()) {
        Log::Warning(navigation::LogNavigation,
                     "The streamed map has no navigation data; the navmesh is built from the "
                     "cells that are loaded now, and cells that load later get none (save the "
                     "level in the editor to store its navigation data)");
        return;
    }

    if (packaged) {
        Log::Warning(navigation::LogNavigation,
                     "No level navigation data is attached; building the navmesh from level "
                     "geometry (save the levels in the editor to store their navigation data)");
    }
}

bool NavigationWorldSubsystem::MainLevelStreams() noexcept {
    Result<bool> streams = world_->With<WorldSettings>(
        world_->LevelWorldSettings(world_->MainLevel()),
        [](const WorldSettings& settings) noexcept { return settings.streaming.enabled; });
    return streams && streams.Value();
}

void NavigationWorldSubsystem::ResetLevelAgents(uint64 replaced, bool all) noexcept {
    if (!levelData_) {
        return;
    }

    // 형상 빌드가 데이터 없는 레벨의 영역도 담았다.
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        entry.waiting = false;
    }

    for (usize i = 0; i < levelData_->agents.Size(); ++i) {
        if (!all && ((replaced >> i) & 1u) == 0) {
            continue;
        }

        navigation::NavAgentLevelState& agentState = levelData_->agents[i];
        agentState.stacks.Clear();
        if (i < navMeshes_.Size()) {
            if (NavMesh::State* state = NavMeshInternal::MutableStateOf(navMeshes_[i])) {
                state->unloadedTiles.Clear();
            }
        }

        agentState.baseBounds.Clear();
        agentState.hasBase = false;
        agentState.captured = false;
        agentState.streamed = navigation::NavStreamedAgent();
    }
}

} // namespace rocks
