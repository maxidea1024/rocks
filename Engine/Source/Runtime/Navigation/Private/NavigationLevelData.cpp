// 레벨 navigation 데이터 붙이기·떼기(Docs/Design/Navigation 5.4·5.5절 NV5a2 — 쌓기, 자리 키우기,
// 미상주 좌표, 시작 빌드 규칙의 Warning).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavBuildLimits.h"
#include "NavDynamicState.h"
#include "NavLevelDataState.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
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
#include <World/LevelTransform.h>
#include <string.h>

namespace rocks {

namespace {

// 로그에 쓰는 레벨 패키지 AssetId다(패키지 없는 레벨은 빈 값).
AssetId LevelAssetOf(World& world, ObjectHandle level) noexcept {
    Result<AssetId> asset = world.GetLevelAsset(level);
    return asset ? asset.Value() : AssetId{};
}

// 설정 agent 이름 글자를 use(StringView)에 넘긴다(설정 Name은 설정 문맥 pool — 없으면 World
// registry pool). 빈 Name은 빈 글자다(기본 agent). 실패: NotReady(이름 pool 없음), 이름 pool의
// 오류.
template <class Use>
Result<void> WithAgentName(World& world, const Name& name, Use&& use) noexcept {
    if (name.IsNone()) {
        use(StringView());
        return Result<void>::Success();
    }

    const config::ConfigContext* context = world.Settings();
    NamePool* pool = context != nullptr && context->Names() != nullptr ? context->Names()
                                                                       : world.Objects().Names();
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<NameLease> lease = pool->Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    use(lease.Value().View());
    return Result<void>::Success();
}

// 설정 agent 이름이 text와 같은지다(WithAgentName과 같은 pool).
Result<bool> AgentNamed(World& world, const Name& name, StringView text) noexcept {
    bool same = false;
    Result<void> read = WithAgentName(world, name, [&](StringView own) noexcept {
        same = own.ByteCount() == text.ByteCount() &&
               memcmp(own.Data(), text.Data(), own.ByteCount()) == 0;
    });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(same);
}

bool HasTileAt(const NavMesh& navMesh, NavTileCoord coord) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    return state != nullptr && state->mesh != nullptr &&
           state->mesh->getTileRefAt(coord.x, coord.y, 0) != 0;
}

} // namespace

bool NavigationWorldSubsystem::LevelDataAttached() const noexcept {
    return levelData_ && !levelData_->levels.IsEmpty();
}

void NavigationWorldSubsystem::OnLevelAdopted(ObjectHandle level) noexcept {
    // 편입이 끝나 그 레벨 smart link 등록이 끝났다(6.11절 ND48).
    WarnUnregisteredLevelLinks(level);
    // 편입 창을 닫는다(5.5절 NV5d — 그 뒤 BeginPlay·게임 갱신의 바뀜은 실행 중 바뀜이다).
    if (dynamic_) {
        (void)dynamic_->adoptingLevels.Erase(level);
    }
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
    return levelData_ && levelData_->levels.Find(level) != nullptr;
}

bool NavigationWorldSubsystem::TileLive(usize agent, NavTileCoord coord) const noexcept {
    if (!DataModeCaptured(agent)) {
        return true;
    }

    if (levelData_->agents[agent].stacks.Find(navigation::TileKeyOf(coord)) != nullptr) {
        return true;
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
    return layers != nullptr && !layers->IsEmpty() && (*layers)[layers->Size() - 1].owner == level;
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
                                                         Array<uint8>& out) noexcept {
    out.Clear();
    // 이 세션에서 지은(또는 데이터를 붙인) navmesh만 내보낸다(5.2절 ND15).
    if (world_ == nullptr || !built_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    Array<Box<double>> boxes(NavigationAllocator());
    if (Result<void> collected = CollectLevelNavBounds(*world_, level, boxes); !collected) {
        return Result<uint32>::Failure(collected.Error());
    }

    // 경계 volume이 없는 레벨도 agent마다 상자 0으로 쓴다(걷는 영역 없음 표지 — 5.4절).
    NamePool* names = world_->Objects().Names();
    NavLevelDataWriter writer;
    Array<NavTileCoord> coords(NavigationAllocator());
    uint32 pending = 0;
    bool written = false;
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        const NavMesh& navMesh = navMeshes_[agent];
        if (!navMesh.IsValid()) {
            Log::Warning(navigation::LogNavigation,
                         "Supported agent {Agent} has no navmesh; its navigation data of level "
                         "{Level} is not saved",
                         agent, LevelAssetOf(*world_, level));
            continue;
        }

        Result<void> added = Result<void>::Success();
        Result<void> named =
            WithAgentName(*world_, agents_[agent].name, [&](StringView text) noexcept {
                added = writer.AddAgent(navMesh, text, boxes.View(), names);
            });
        if (!named) {
            return Result<uint32>::Failure(named.Error());
        }

        if (!added) {
            return Result<uint32>::Failure(added.Error());
        }

        written = true;
        // 그 레벨 tile 가운데 대기 중이거나 짓는 중인 좌표를 센다(상자가 겹쳐도 한 번).
        coords.Clear();
        const double tileWidth =
            static_cast<double>(NavMeshInternal::StateOf(navMesh)->plan.tileWidth);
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
        for (usize i = 0; i < coords.Size(); ++i) {
            if ((i == 0 || navigation::TileCoordBefore(coords[i - 1], coords[i])) &&
                (IsTilePending(agent, coords[i]) || IsTileBuilding(agent, coords[i]))) {
                ++pending;
            }
        }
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

void NavigationWorldSubsystem::OnLevelAdopting(ObjectHandle level,
                                               Span<const uint8> data) noexcept {
    if (world_ == nullptr) {
        return;
    }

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
        if (data.IsEmpty()) {
            return;
        }

        Log::Debug(navigation::LogNavigation,
                   "Navigation data of level {Level} is not used: only Static and "
                   "DynamicModifiersOnly game worlds without invoker tiles attach level "
                   "navigation data",
                   LevelAssetOf(*world_, level));
        return;
    }

    // 옮긴 레벨(Docs/Design/Prefab 16.42절 T6): 저장 tile은 레벨 좌표의 축 정렬 격자라 레벨
    // Transform으로 옮겨 붙일 수 없다. 붙이지 않고 알린 뒤 쓸 데이터가 없는 레벨로 다룬다(UE는
    // 그대로 붙여 원래 자리에 길이 생긴다 — 조용한 오동작이라 따르지 않는다).
    bool moved = false;
    if (!data.IsEmpty()) {
        Result<Transform> levelTransform = world_->GetLevelTransform(level);
        moved = levelTransform && !IsIdentityLevelTransform(levelTransform.Value());
        if (moved) {
            Log::Warning(navigation::LogNavigation,
                         "Level {Level} was adopted with a level transform; its saved navigation "
                         "tiles are in the level's own coordinates and were not attached; "
                         "generate navigation at runtime for moved levels",
                         LevelAssetOf(*world_, level));
        }
    }

    navigation::NavLevelDataState& state = *levelData_;
    const bool first = state.levels.IsEmpty();
    const LevelAttach attached =
        data.IsEmpty() || moved ? LevelAttach::Unusable : AttachLevel(level, data);
    // 걷는 영역이 없는 레벨은 붙일 것도 알릴 것도 없다(데이터 모드에도 들지 않는다).
    if (attached == LevelAttach::NoArea) {
        if (!state.levelsWithoutArea.Add(level)) {
            Log::Warning(navigation::LogNavigation,
                         "Level {Level} has no walkable area but could not be recorded "
                         "(OutOfMemory); the start build may warn about it",
                         LevelAssetOf(*world_, level));
        }

        return;
    }

    if (attached == LevelAttach::Attached) {
        // 처음 붙은 데이터가 형상 빌드를 대신하므로, 앞서 데이터 없이 편입한 레벨은 이제 구멍이다.
        if (first) {
            for (const ObjectHandle earlier : state.levelsWithoutData) {
                WarnLevelWithoutData(earlier);
            }

            state.levelsWithoutData.Clear();
            // 형상 빌드 재시도는 Rebuild가 거부하므로 그친다.
            if (fullRebuildRequested_ || buildRetrying_) {
                Log::Info(navigation::LogNavigation,
                          "Level navigation data is attached; the pending navmesh build from "
                          "level geometry is cancelled");
                fullRebuildRequested_ = false;
                buildRetrying_ = false;
            }
        }

        return;
    }

    // 쓸 데이터가 없는 레벨이다(5.2절 ND20). 데이터가 붙어 있으면 바로 알린다. 첫 빌드 뒤면
    // Static은 다시 짓지 않으므로 패키지 레벨만 알린다(코드로 만든 레벨은 저장 데이터가 없다). 그
    // 전이면 기억한다(데이터가 먼저 붙으면 그때 알리고, 형상 빌드면 잊는다).
    if (!state.levels.IsEmpty()) {
        WarnLevelWithoutData(level);
    } else if (built_ || geometryBuilt_) {
        if (!LevelAssetOf(*world_, level).IsNull()) {
            WarnLevelWithoutData(level);
        }
    } else if (!state.levelsWithoutData.TryPushBack(level)) {
        WarnLevelWithoutData(level);
    }
}

void NavigationWorldSubsystem::OnLevelRemoving(ObjectHandle level) noexcept {
    // 떼기는 Tick 밖에서 navmesh를 바꾸므로 비동기 경로 작업을 먼저 멈춘다(6.5절 ND31).
    StopAsyncQueries();
    // 내리는 레벨의 고정 형상은 바로 뺀다(5.5절 NV5d — Unregistered를 기다리지 않는다).
    if (dynamic_) {
        DropFrozenLevel(level);
    }

    if (!levelData_) {
        return;
    }

    navigation::NavLevelDataState& state = *levelData_;
    (void)state.levelsWithoutArea.Erase(level);
    for (usize i = 0; i < state.levelsWithoutData.Size(); ++i) {
        if (state.levelsWithoutData[i] == level) {
            (void)state.levelsWithoutData.TryRemoveAtSwap(i);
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

    // 셀에 나눈 데이터를 붙이는 일은 NV9b다(Docs/Design/Navigation 8.6절). 그 전에는 쿠킹도 만들지
    // 않는다.
    if (opened.Value().Kind() != NavLevelDataKind::Whole) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} is split into streaming cells, which this "
                     "engine version cannot attach; the level has no navigation data",
                     asset);
        return LevelAttach::Unusable;
    }

    // 모든 agent의 상자가 0이면 걷는 영역 없음 표지다(5.4절 — 경계 volume 없는 레벨).
    const Span<const NavLevelAgent> agentData = opened.Value().Agents();
    bool noArea = !agentData.IsEmpty();
    for (const NavLevelAgent& one : agentData) {
        noArea = noArea && one.boxes.IsEmpty();
    }

    if (noArea) {
        return LevelAttach::NoArea;
    }

    // agent 이름을 모두 먼저 맞춰 붙이기 도중에는 실패로 빠지지 않게 한다.
    Array<usize> matched(NavigationAllocator());
    if (!matched.TryResize(agentData.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be attached (OutOfMemory)", asset);
        return LevelAttach::Unusable;
    }

    for (usize k = 0; k < agentData.Size(); ++k) {
        matched[k] = agents_.Size();
        for (usize i = 0; i < agents_.Size(); ++i) {
            Result<bool> named = AgentNamed(*world_, agents_[i].name, agentData[k].name);
            if (!named) {
                Log::Warning(navigation::LogNavigation,
                             "Navigation data of level {Level}: supported agent names could not "
                             "be read ({Error}); the level has no navigation data",
                             asset, ErrorCodeName(named.Error()));
                return LevelAttach::Unusable;
            }

            if (named.Value()) {
                matched[k] = i;
                break;
            }
        }
    }

    // 기록 자리를 먼저 잡아 tile을 붙인 뒤에는 기록이 실패하지 않게 한다.
    navigation::NavAttachedLevel record;
    if (!state.levels.Reserve(state.levels.Count() + 1) ||
        !record.parts.TryReserve(agentData.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be attached (OutOfMemory)", asset);
        return LevelAttach::Unusable;
    }

    NamePool* names = world_->Objects().Names();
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

        Result<ContentHash> fingerprint =
            NavBuildFingerprint(agents_[agent].agent, agents_[agent].generation, areas_, names);
        if (!fingerprint) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation settings fingerprint of agent {Agent} could not be computed "
                         "({Error}); the navigation data of level {Level} for it is skipped",
                         agent, ErrorCodeName(fingerprint.Error()), asset);
            continue;
        }

        if (!(fingerprint.Value() == agentData[k].fingerprint)) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}) was built with "
                         "different navigation settings; rebuild the level's navigation data",
                         asset, agent);
            continue;
        }

        navigation::NavLevelAgentPart part;
        // 짓는 중 job 결과가 붙일 tile을 덮지 않게 한다(5.5절 NV5d 붙이기 세대).
        BumpAttachStamp(agent);
        if (AttachLevelAgent(level, agentData[k], agent, part)) {
            (void)record.parts.TryPushBack(Move(part));
        }
    }

    if (record.parts.IsEmpty()) {
        return LevelAttach::Unusable;
    }

    // 데이터에 없는 지원 agent는 그 레벨 영역에 navmesh가 없다(조용한 구멍을 두지 않는다). 데이터에
    // 있었지만 버린 agent는 위에서 이미 알렸다.
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        bool inData = false;
        for (const usize one : matched) {
            inData = inData || one == agent;
        }

        if (inData) {
            continue;
        }

        Result<void> named =
            WithAgentName(*world_, agents_[agent].name, [&](StringView name) noexcept {
                Log::Warning(navigation::LogNavigation,
                             "Navigation data of level {Level} has no data for supported agent "
                             "'{Agent}'; that agent has no navmesh in the level's area (rebuild "
                             "and save the level's navigation data)",
                             asset, name);
            });
        if (!named) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} has no data for supported agent "
                         "#{Agent}; that agent has no navmesh in the level's area (rebuild and "
                         "save the level's navigation data)",
                         asset, agent);
        }
    }

    if (!state.levels.Insert(level, Move(record))) {
        // 자리를 잡았으므로 오지 않는다. 오면 붙인 tile을 되돌린다(record는 그대로다).
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be recorded; detaching it", asset);
        DetachLevel(level, record);
        return LevelAttach::Unusable;
    }

    return LevelAttach::Attached;
}

bool NavigationWorldSubsystem::AttachLevelAgent(ObjectHandle level, const NavLevelAgent& data,
                                                usize agent,
                                                navigation::NavLevelAgentPart& part) noexcept {
    navigation::NavAgentLevelState& agentState = levelData_->agents[agent];
    const AssetId asset = LevelAssetOf(*world_, level);
    NavMesh& navMesh = navMeshes_[agent];
    // navmesh가 없으면 데이터만 있는 navmesh를 만든다(5.5절 붙이기 3 — 원점은 데이터 원점, 자리는
    // tile 수 × 여유 배수).
    const bool created = !navMesh.IsValid();
    if (created) {
        const uint64 wanted = math::Max<uint64>(uint64{1}, static_cast<uint64>(data.tiles.Size()) *
                                                               navigation::NavTilePoolHeadroom);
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

    // 붙일 tile을 모두 먼저 옮겨 만든다(그동안 byte 두 벌 — 5.5절 비용).
    Array<NavTileData> tiles(NavigationAllocator());
    if (!tiles.TryReserve(data.tiles.Size()) || !part.tiles.TryReserve(data.tiles.Size()) ||
        !part.boxes.TryAppend(data.boxes.View())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} (agent {Agent}) could not be attached "
                     "(OutOfMemory)",
                     asset, agent);
        return drop();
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
            return drop();
        }

        (void)tiles.TryPushBack(Move(tile.Value()));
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

    // 자리가 모자라면 두 배로 키운다(5.5절 — 실패하면 지금 navmesh 그대로). 상한을 넘는 tile은
    // 버린다.
    uint64 added = 0;
    for (const NavTileData& tile : tiles) {
        added += HasTileAt(navMesh, tile.Coord()) ? 0u : 1u;
    }

    const uint64 needed = uint64{navMesh.TileCount()} + added;
    const uint64 pool = navMesh.TilePoolSize();
    usize attachable = tiles.Size();
    if (needed > pool) {
        const uint64 grown = math::Min(math::Max(pool * 2u, needed), navigation::NavMaxTiles);
        if (Result<void> resized =
                NavMeshBuilder::ResizeTilePool(navMesh, static_cast<uint32>(grown));
            !resized) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tile pool could not grow to {Tiles} tiles for the navigation "
                         "data of level {Level} (agent {Agent}): {Error}; the data is dropped",
                         grown, asset, agent, ErrorCodeName(resized.Error()));
            (void)RefreshLevelBounds(agent, nullptr);
            return drop();
        }

        // 다시 붙인 tile의 smart link를 표와 맞춘다(6.11절 ND48).
        PaintCustomLinks(agent, {}, true);

        if (needed > grown) {
            const uint64 dropped = needed - grown;
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}) exceeds the navmesh "
                         "tile limit {Limit}; {Dropped} tiles are dropped",
                         asset, agent, navigation::NavMaxTiles, dropped);
            attachable =
                tiles.Size() - static_cast<usize>(math::Min<uint64>(dropped, tiles.Size()));
        }
    }

    // 좌표마다 쌓는다(5.2절 ND21 — 앞 tile은 떼어 아래 항목으로 둔다).
    for (usize i = 0; i < attachable; ++i) {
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
                         asset, agent, i, tiles.Size());
            break;
        }

        Array<navigation::NavTileLayer>& layers = *stack.Value().value;
        Result<NavTileData> taken = NavMeshBuilder::TakeTile(navMesh, coord);
        if (!taken) {
            if (layers.IsEmpty()) {
                (void)agentState.stacks.Erase(key);
            }

            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}): {Attached} of {Total} "
                         "tiles attached ({Error})",
                         asset, agent, i, tiles.Size(), ErrorCodeName(taken.Error()));
            break;
        }

        // 떼어 낸 tile은 지금 맨 위 항목의 byte다(쌓기가 없으면 형상 빌드 tile).
        if (!taken.Value().IsEmpty()) {
            if (layers.IsEmpty()) {
                (void)layers.TryPushBack(navigation::NavTileLayer{ObjectHandle{}, NavTileData()});
            }

            layers[layers.Size() - 1].tile = Move(taken.Value());
        }

        NavTileData one[] = {Move(tiles[i])};
        if (Result<void> committed = NavMeshBuilder::CommitTiles(navMesh, one); !committed) {
            // 떼어 낸 tile을 되돌린다(같은 빌드 번호라 붙는다).
            if (!layers.IsEmpty()) {
                NavTileData back[] = {Move(layers[layers.Size() - 1].tile)};
                if (Result<void> restored = NavMeshBuilder::CommitTiles(navMesh, back); !restored) {
                    Log::Warning(navigation::LogNavigation,
                                 "Navmesh tile ({X}, {Y}) of agent {Agent} could not be restored "
                                 "after a failed attach ({Error}); the tile is missing",
                                 coord.x, coord.y, agent, ErrorCodeName(restored.Error()));
                } else {
                    // 보관 byte는 옛 칠하기를 담는다(6.11절 ND48).
                    PaintCustomLinks(agent, Span<const NavTileCoord>(&coord, 1), false);
                }

                if (layers.Size() == 1 && layers[0].owner.IsNull()) {
                    (void)agentState.stacks.Erase(key);
                }
            } else {
                (void)agentState.stacks.Erase(key);
            }

            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}): {Attached} of {Total} "
                         "tiles attached ({Error})",
                         asset, agent, i, tiles.Size(), ErrorCodeName(committed.Error()));
            break;
        }

        // 붙인 tile의 smart link를 표와 맞춘다(6.11절 ND48).
        PaintCustomLinks(agent, Span<const NavTileCoord>(&coord, 1), false);
        (void)layers.TryPushBack(navigation::NavTileLayer{level, NavTileData()});
        (void)part.tiles.TryPushBack(key);
        (void)NavMeshInternal::MutableStateOf(navMesh)->unloadedTiles.Erase(key);
    }

    return true;
}

void NavigationWorldSubsystem::DetachLevel(ObjectHandle level,
                                           navigation::NavAttachedLevel& record) noexcept {
    const AssetId asset = LevelAssetOf(*world_, level);
    for (navigation::NavLevelAgentPart& part : record.parts) {
        BumpAttachStamp(part.agent);
        navigation::NavAgentLevelState& agentState = levelData_->agents[part.agent];
        NavMesh& navMesh = navMeshes_[part.agent];
        // 붙인 tile이 있었으므로 navmesh 상태가 있다(없으면 기록 실패로 알린다).
        NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
        bool restoreFailed = false;
        for (const uint64 key : part.tiles) {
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

            // 맨 위가 아니면 쌓기에서만 뺀다(5.5절 떼기).
            if (at + 1 < layers->Size()) {
                (void)layers->TryRemoveAt(at);
                continue;
            }

            const NavTileCoord coord = navigation::TileOfKey(key);
            (void)layers->TryPopBack();
            if (layers->IsEmpty()) {
                if (!NavMeshBuilder::RemoveTile(navMesh, coord)) {
                    restoreFailed = true;
                }

                (void)agentState.stacks.Erase(key);
                if (state == nullptr || !state->unloadedTiles.Add(key)) {
                    restoreFailed = true;
                }

                continue;
            }

            // 아래 항목의 tile을 다시 붙인다(commit이 지금 tile을 바꾼다).
            NavTileData back[] = {Move((*layers)[layers->Size() - 1].tile)};
            if (!NavMeshBuilder::CommitTiles(navMesh, back)) {
                (void)NavMeshBuilder::RemoveTile(navMesh, coord);
                (void)agentState.stacks.Erase(key);
                if (state != nullptr) {
                    (void)state->unloadedTiles.Add(key);
                }

                restoreFailed = true;
                continue;
            }

            // 보관 byte는 옛 칠하기를 담는다(6.11절 ND48).
            PaintCustomLinks(part.agent, Span<const NavTileCoord>(&coord, 1), false);

            // 저장 당시 tile이라 그 뒤 modifier 바뀜을 다시 짓는다(5.5절 NV5d).
            QueueRestoredTile(part.agent, coord);

            // 형상 빌드 tile 하나만 남으면 쌓기가 필요 없다.
            if (layers->Size() == 1 && (*layers)[0].owner.IsNull()) {
                (void)agentState.stacks.Erase(key);
            }
        }

        if (restoreFailed) {
            Log::Warning(navigation::LogNavigation,
                         "Detaching the navigation data of level {Level} (agent {Agent}) could not "
                         "restore every covered tile or record it as unloaded",
                         asset, part.agent);
        }

        if (Result<void> bounded = RefreshLevelBounds(part.agent, nullptr); !bounded) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh bounds of agent {Agent} could not shrink after level {Level} "
                         "was removed ({Error})",
                         part.agent, asset, ErrorCodeName(bounded.Error()));
            continue;
        }

        DropTilesLeftOutside(part);
    }
}

void NavigationWorldSubsystem::DropTilesLeftOutside(
    const navigation::NavLevelAgentPart& part) noexcept {
    // 저장 때 빈 좌표를 다시 지어 생긴 tile은 쌓기 밖이다(5.5절 NV5d 재확인 M-A). 뗀 레벨 상자
    // 안에서 쌓기에도 줄어든 경계에도 없는 좌표의 tile은 지우고 미상주로 둔다.
    NavMesh& navMesh = navMeshes_[part.agent];
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return;
    }

    const navigation::NavAgentLevelState& agentState = levelData_->agents[part.agent];
    const double width = static_cast<double>(state->plan.tileWidth);
    usize failed = 0;
    for (const Box<double>& box : part.boxes) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, state->origin, width);
        for (double y = range.firstY; y <= range.lastY; y += 1.0) {
            for (double x = range.firstX; x <= range.lastX; x += 1.0) {
                const NavTileCoord coord{static_cast<int32>(x), static_cast<int32>(y)};
                const uint64 key = navigation::TileKeyOf(coord);
                if (!HasTileAt(navMesh, coord) || agentState.stacks.Find(key) != nullptr ||
                    navigation::InBoundsTiles(state->bounds.View(), state->origin, width, coord)) {
                    continue;
                }

                if (!NavMeshBuilder::RemoveTile(navMesh, coord) || !state->unloadedTiles.Add(key)) {
                    ++failed;
                }
            }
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
        packaged = packaged || (asset && !asset.Value().IsNull() &&
                                !levelData_->levelsWithoutArea.Contains(level));
    });
    if (packaged) {
        Log::Warning(navigation::LogNavigation,
                     "No level navigation data is attached; building the navmesh from level "
                     "geometry (save the levels in the editor to store their navigation data)");
    }
}

void NavigationWorldSubsystem::ResetLevelAgents(uint64 replaced, bool all) noexcept {
    if (!levelData_) {
        return;
    }

    levelData_->levelsWithoutData.Clear();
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
    }
}

} // namespace rocks
