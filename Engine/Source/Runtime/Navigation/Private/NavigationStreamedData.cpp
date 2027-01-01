// 셀로 나눈 레벨 navigation 데이터의 붙이기·떼기다(Docs/Design/Navigation 8.6절 NV9b·NV9e — 주
// 데이터와 셀 데이터 맞추기, 좌표마다 job 버리기, 여러 Tick에 나누는 줄).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDynamicState.h"
#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavLevelLedger.h"
#include "NavLinkTable.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Component.generated.h>
#include <World/Component.h>

namespace rocks {

bool NavigationWorldSubsystem::IsLeftoverNavMesh(usize agent) const noexcept {
    const navigation::NavAgentLevelState& agentState = levelData_->agents[agent];
    bool used = !agentState.captured || agentState.hasBase || !agentState.stacks.IsEmpty();
    levelData_->levels.ForEach(
        [&](const ObjectHandle&, const navigation::NavAttachedLevel& record) noexcept {
            for (const navigation::NavLevelAgentPart& part : record.parts) {
                used = used || part.agent == agent;
            }
        });
    return !used;
}

void NavigationWorldSubsystem::DiscardTileJob(usize agent, NavTileCoord coord) noexcept {
    if (!dynamic_ || agent >= dynamic_->pending.Size() ||
        !dynamic_->pending[agent].building.Contains(navigation::PendingTileKey(coord))) {
        return;
    }

    for (UniquePtr<navigation::NavTileJob>& job : dynamic_->jobs) {
        if (job && job->agent == agent && job->coord == coord) {
            job->stale = true;
        }
    }
}

void NavigationWorldSubsystem::DropStreamedData(ObjectHandle main) noexcept {
    // 옛 셀 Level이 아직 World에 있어도 뗀다. 그 뒤 그 Level이 내려갈 때는 할 일이 없다.
    navigation::NavLevelDataState& state = *levelData_;
    for (;;) {
        ObjectHandle cell;
        state.levels.ForEach(
            [&](const ObjectHandle& level, const navigation::NavAttachedLevel& record) noexcept {
                if (record.cell) {
                    cell = level;
                }
            });
        if (cell.IsNull()) {
            break;
        }

        DetachRecordedLevel(cell);
    }

    // 새 주 데이터는 원점이 다를 수 있으므로 떼기를 미루지 않는다(8.6.1절).
    ProcessCellWork(NumericLimits<usize>::Max());

    for (usize agent = 0; agent < state.agents.Size(); ++agent) {
        // 떼면 같은 Level을 가진 다른 agent의 기록도 함께 비워진다.
        const ObjectHandle owner = state.agents[agent].streamed.level;
        if (!owner.IsNull()) {
            DetachRecordedLevel(owner);
        }
    }

    // 원점과 지문이 같으면 새 맵에 붙을 수 있으므로 장부에서도 지운다.
    ForgetStreamedLevels(main);
}

void NavigationWorldSubsystem::RetireEarlierLevels(ObjectHandle main) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    World& world = *world_;
    state.retiredLevels.Clear();
    bool recorded = true;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        Result<bool> leaving = world.IsLevelPendingDestroy(level);
        const bool retired = (leaving && leaving.Value()) || navigation::IsCellLevel(world, level);
        if (level != main && retired) {
            recorded = state.retiredLevels.Add(level).IsOk() && recorded;
        }
    });
    if (!recorded) {
        Log::Warning(navigation::LogNavigation,
                     "Levels of the previous map could not be recorded for level {Level} "
                     "(OutOfMemory); their removal may rebuild navmesh tiles that did not change",
                     navigation::LevelAssetOf(world, main));
    }
}

void NavigationWorldSubsystem::ForgetEarlierMap(ObjectHandle main) noexcept {
    RetireEarlierLevels(main);
    World& world = *world_;
    // 색인을 켜기 전에는 쌓인 통지가 없다. 채우기가 저장하지 않은 요소를 쌓는다.
    if (!dynamic_ || !dynamic_->index.IsActive()) {
        return;
    }

    // 이미 쌓인 통지는 앞 맵에서 일어난 일이다. 스트리밍 통지로 바꾸면 새 맵의 바뀐 좌표에 적히지
    // 않고, 셀로 나누지 않은 agent는 그대로 처리한다.
    for (navigation::NavDirtyArea& area : dynamic_->dirtyAreas) {
        area.origin.streaming = true;
    }

    auto retire = [&](ObjectHandle component, navigation::NavNoticeOrigin& origin) noexcept {
        (void)world.With<Component>(component, [&](Component& value) noexcept {
            if (IsRetiredLevel(LevelOfComponent(value))) {
                origin = navigation::NavNoticeOrigin{ObjectHandle{}, true};
            }
        });
    };
    for (navigation::NavPendingLink& pending : links_->pending) {
        retire(pending.component, pending.origin);
    }

    dynamic_->relevantPending.ForEach(
        [&](const ObjectHandle& component, navigation::NavNoticeOrigin& origin) noexcept {
            retire(component, origin);
        });
    for (auto [component, pending] : dynamic_->instancePending) {
        retire(component, pending.origin);
        // 앞 맵의 형상은 새 맵의 tile에 들지 않는다(FreezeWorldGeometry와 같다).
        if (pending.freezes && IsRetiredLevel(pending.frozenOrigin.adoptedLevel)) {
            pending.freezes = false;
        }
    }

    // 앞 맵 때부터 있던 다른 레벨의 요소는 새 맵이 저장한 tile에 없다.
    if (Result<void> pushed = PushUnstoredElements(); !pushed) {
        RequestFullRebuild("elements outside the streamed map", pushed.Error());
    }
}

void NavigationWorldSubsystem::DropGoneRetiredLevels() noexcept {
    if (!levelData_ || levelData_->retiredLevels.IsEmpty()) {
        return;
    }

    bool any = false;
    levelData_->retiredLevels.ForEach(
        [&](ObjectHandle level) noexcept { any = any || world_->HasLevel(level); });
    if (!any) {
        levelData_->retiredLevels.Clear();
    }
}

navigation::NavCellWork* NavigationWorldSubsystem::FindCellAttach(ObjectHandle level) noexcept {
    for (usize i = 0; levelData_ && i < levelData_->cellWork.Size(); ++i) {
        navigation::NavCellWork& work = levelData_->cellWork[i];
        if (!work.detach && work.level == level) {
            return &work;
        }
    }

    return nullptr;
}

void NavigationWorldSubsystem::AttachCell(ObjectHandle level, Span<const uint8> data,
                                          uint32 agents) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    navigation::NavAttachedLevel fresh;
    const AssetId asset = navigation::LevelAssetOf(*world_, level);
    const int32 cellIndex = navigation::CellIndexOf(*world_, level);
    fresh.asset = asset;
    fresh.cellIndex = cellIndex;
    fresh.cell = true;
    Result<NavLevelData> opened = NavLevelData::OpenFrame(data);
    if (!opened) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} could not be "
                     "opened ({Error}); the cell has no navmesh",
                     cellIndex, asset, ErrorCodeName(opened.Error()));
        return;
    }

    if (opened.Value().Kind() != NavLevelDataKind::Cell) {
        Log::Warning(navigation::LogNavigation,
                     "Streaming cell {Cell} of level {Level} has navigation data that is not cell "
                     "data; the cell has no navmesh",
                     cellIndex, asset);
        return;
    }

    const Span<const NavLevelAgent> agentData = opened.Value().Agents();
    Array<usize> matched(NavigationAllocator());
    if (!MatchLevelAgents(level, agentData, matched)) {
        return;
    }

    // 줄과 기록의 자리를 먼저 잡아 넣는 도중에는 실패하지 않게 한다. 다른 agent의 몫을 이미 붙인
    // 셀이면 그 기록과 줄의 일에 더한다.
    bool reserved = state.levels.Reserve(state.levels.Count() + 1).IsOk() &&
                    state.cellWork.TryReserve(state.cellWork.Size() + 1).IsOk();
    if (reserved && !state.levels.Contains(level)) {
        reserved = state.levels.Insert(level, Move(fresh)).IsOk();
    }

    if (reserved && FindCellAttach(level) == nullptr) {
        navigation::NavCellWork work;
        work.level = level;
        work.data = Move(opened.Value());
        (void)state.cellWork.TryPushBack(Move(work));
    }

    navigation::NavAttachedLevel* const found = state.levels.Find(level);
    navigation::NavCellWork* const work = FindCellAttach(level);
    if (!reserved || found == nullptr || work == nullptr ||
        !found->parts.TryReserve(found->parts.Size() + agentData.Size()) ||
        !work->sources.TryReserve(work->sources.Size() + agentData.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} could not be "
                     "attached (OutOfMemory)",
                     cellIndex, asset);
        DropEmptyCellAttach(level);
        return;
    }

    navigation::NavAttachedLevel& record = *found;
    const uint64 order = ledger_->Find(level)->order;
    for (usize k = 0; k < agentData.Size(); ++k) {
        // 지원하지 않는 agent와 주 데이터를 버린 agent는 주 Level을 붙일 때 알렸다.
        const usize agent = matched[k];
        if (agent < agents_.Size() && ((agents >> agent) & 1u) == 0) {
            continue;
        }

        if (agent == agents_.Size() || state.agents[agent].streamed.level.IsNull()) {
            Log::Debug(navigation::LogNavigation,
                       "Streaming cell {Cell} of level {Level} has navigation data for agent "
                       "'{Agent}', which has no data in the main level; it is skipped",
                       record.cellIndex, record.asset, agentData[k].name);
            continue;
        }

        if (!MatchesMainData(record, agentData[k], agent)) {
            continue;
        }

        navigation::NavLevelAgentPart part;
        part.agent = agent;
        part.order = order;
        if (!part.tiles.TryReserve(agentData[k].tiles.Size())) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of streaming cell {Cell} of level {Level} (agent "
                         "{Agent}) could not be attached (OutOfMemory)",
                         record.cellIndex, record.asset, agent);
            continue;
        }

        (void)record.parts.TryPushBack(Move(part));
        (void)work->sources.TryPushBack(navigation::NavCellSource{agent, k});
    }

    DropEmptyCellAttach(level);
    FinishCellWorkIfImmediate();
}

void NavigationWorldSubsystem::DropEmptyCellAttach(ObjectHandle level) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    for (usize i = 0; i < state.cellWork.Size(); ++i) {
        const navigation::NavCellWork& work = state.cellWork[i];
        if (!work.detach && work.level == level) {
            if (!work.sources.IsEmpty()) {
                return;
            }

            (void)state.cellWork.TryRemoveAt(i);
            break;
        }
    }

    FinishCellAttach(level);
}

bool NavigationWorldSubsystem::MatchesMainData(const navigation::NavAttachedLevel& record,
                                               const NavLevelAgent& data,
                                               usize agent) const noexcept {
    const navigation::NavStreamedAgent& main = levelData_->agents[agent].streamed;
    if (data.fingerprint == main.fingerprint && data.origin == main.origin &&
        data.tileWidth == main.tileWidth) {
        return true;
    }

    Log::Warning(navigation::LogNavigation,
                 "Navigation data of streaming cell {Cell} of level {Level} (agent {Agent}) does "
                 "not match the data of the main level; it is dropped (cook the level again)",
                 record.cellIndex, record.asset, agent);
    return false;
}

NavigationWorldSubsystem::CellBatch NavigationWorldSubsystem::AttachCellBatch(
    ObjectHandle level, const navigation::NavAttachedLevel& record, const NavLevelAgent& data,
    usize first, usize count, navigation::NavLevelAgentPart& part) noexcept {
    const usize agent = part.agent;
    const navigation::NavStreamedAgent& main = levelData_->agents[agent].streamed;
    Array<NavTileData> tiles(NavigationAllocator());
    if (!tiles.TryReserve(count)) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} (agent {Agent}): "
                     "{Attached} of {Total} tiles attached (OutOfMemory)",
                     record.cellIndex, record.asset, agent, part.tiles.Size(), data.tiles.Size());
        return CellBatch::Stopped;
    }

    for (usize i = first; i < first + count; ++i) {
        const NavTileCoord source = data.tiles[i].coord;
        if (!NavLevelData::IsTileValid(data.tiles[i])) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of streaming cell {Cell} of level {Level} (agent "
                         "{Agent}) has a damaged tile ({X}, {Y}); the cell has no navmesh",
                         record.cellIndex, record.asset, agent, source.x, source.y);
            return CellBatch::Invalid;
        }

        Result<NavTileData> tile = NavMeshBuilder::LevelTile(navMeshes_[agent], data, i);
        if (!tile && tile.Error() == ErrorCode::OutOfMemory) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of streaming cell {Cell} of level {Level} (agent "
                         "{Agent}): {Attached} of {Total} tiles attached (OutOfMemory)",
                         record.cellIndex, record.asset, agent, part.tiles.Size(),
                         data.tiles.Size());
            return CellBatch::Stopped;
        }

        if (!tile) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of streaming cell {Cell} of level {Level} (agent "
                         "{Agent}) has tile ({X}, {Y}) that cannot be placed on the navmesh "
                         "({Error}); the cell has no navmesh",
                         record.cellIndex, record.asset, agent, source.x, source.y,
                         ErrorCodeName(tile.Error()));
            return CellBatch::Invalid;
        }

        const NavTileCoord coord = tile.Value().Coord();
        if (!main.coords.Contains(navigation::TileKeyOf(coord))) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of streaming cell {Cell} of level {Level} (agent "
                         "{Agent}) has tile ({X}, {Y}) that the main level does not list; the "
                         "cell has no navmesh (cook the level again)",
                         record.cellIndex, record.asset, agent, coord.x, coord.y);
            return CellBatch::Invalid;
        }

        (void)tiles.TryPushBack(Move(tile.Value()));
    }

    usize attachable = 0;
    const usize rest = data.tiles.Size() - first - count;
    if (!GrowForLevelTiles(level, agent, tiles.View(), rest, attachable)) {
        return CellBatch::Stopped;
    }

    // 짓는 중인 결과가 붙일 tile을 덮지 않게 한다. agent 전체 세대는 올리지 않는다(8.6절).
    for (usize i = 0; i < attachable; ++i) {
        DiscardTileJob(agent, tiles[i].Coord());
    }

    const bool stacked = StackLevelTiles(level, agent, Span<NavTileData>(tiles.Data(), attachable),
                                         data.tiles.Size(), part);
    return stacked && attachable == count ? CellBatch::Attached : CellBatch::Stopped;
}

bool NavigationWorldSubsystem::StepCellAttach(navigation::NavCellWork& work, usize& left) noexcept {
    // 붙이기가 줄에 있는 동안 셀의 기록은 늘 있다(내려가면 붙이기를 먼저 뺀다).
    navigation::NavAttachedLevel* record = levelData_->levels.Find(work.level);
    if (record == nullptr) {
        work.part = work.sources.Size();
        return true;
    }

    while (left > 0 && work.part < work.sources.Size()) {
        const navigation::NavCellSource source = work.sources[work.part];
        navigation::NavLevelAgentPart* const part = record->Part(source.agent);
        const NavLevelAgent& data = work.data.Agents()[source.data];
        // 주 Level이 내려갔으면 남은 tile은 놓을 자리가 없다.
        bool finished = part == nullptr || levelData_->agents[source.agent].streamed.level.IsNull();
        if (!finished) {
            const usize count = math::Min(left, data.tiles.Size() - work.tile);
            const CellBatch batch =
                AttachCellBatch(work.level, *record, data, work.tile, count, *part);
            if (batch == CellBatch::Invalid) {
                return false;
            }

            left -= count;
            work.tile += count;
            finished = batch == CellBatch::Stopped || work.tile == data.tiles.Size();
        }

        if (finished) {
            ++work.part;
            work.tile = 0;
        }
    }

    return true;
}

void NavigationWorldSubsystem::StepCellDetach(navigation::NavCellWork& work, usize& left) noexcept {
    const navigation::NavAttachedLevel& record = work.record;
    while (left > 0 && work.part < record.parts.Size()) {
        const navigation::NavLevelAgentPart& part = record.parts[work.part];
        const usize count = math::Min(left, part.tiles.Size() - work.tile);
        if (!DetachLevelTiles(work.level, true, part, work.tile, count)) {
            work.restoreFailed = true;
        }

        left -= count;
        work.tile += count;
        if (work.tile < part.tiles.Size()) {
            continue;
        }

        if (work.restoreFailed) {
            WarnDetachIncomplete(record, part.agent);
        }

        ++work.part;
        work.tile = 0;
        work.restoreFailed = false;
    }
}

void NavigationWorldSubsystem::FinishCellAttach(ObjectHandle level) noexcept {
    navigation::NavAttachedLevel* record = levelData_->levels.Find(level);
    if (record == nullptr) {
        return;
    }

    for (usize i = record->parts.Size(); i > 0; --i) {
        if (record->parts[i - 1].tiles.IsEmpty()) {
            (void)record->parts.TryRemoveAt(i - 1);
        }
    }

    if (record->parts.IsEmpty()) {
        (void)levelData_->levels.Erase(level);
    }

    if (navigation::NavLedgerLevel* entry = ledger_->Find(level)) {
        ReleaseUnusedBytes(*entry);
    }
}

void NavigationWorldSubsystem::QueueCellDetach(ObjectHandle level,
                                               navigation::NavAttachedLevel&& record) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    if (!state.cellWork.TryReserve(state.cellWork.Size() + 1)) {
        // 줄에 넣지 못하면 나누지 않고 지금 뗀다. 끝 상태는 같다.
        DetachLevel(level, record);
        return;
    }

    navigation::NavCellWork work;
    work.level = level;
    work.detach = true;
    work.record = Move(record);
    (void)state.cellWork.TryPushBack(Move(work));
    FinishCellWorkIfImmediate();
}

void NavigationWorldSubsystem::ProcessCellWork(usize limit) noexcept {
    if (!levelData_) {
        return;
    }

    Array<navigation::NavCellWork>& queue = levelData_->cellWork;
    usize left = limit;
    while (left > 0 && !queue.IsEmpty()) {
        navigation::NavCellWork& work = queue[0];
        if (work.detach) {
            StepCellDetach(work, left);
            if (work.part == work.record.parts.Size()) {
                (void)queue.TryRemoveAt(0);
            }

            continue;
        }

        const ObjectHandle level = work.level;
        if (!StepCellAttach(work, left)) {
            // 붙인 tile의 떼기는 줄 끝에 들어간다.
            DetachRecordedLevel(level);
            ForgetLevelData(level);
            continue;
        }

        if (work.part == work.sources.Size()) {
            (void)queue.TryRemoveAt(0);
            FinishCellAttach(level);
        }
    }
}

void NavigationWorldSubsystem::FinishCellWorkIfImmediate() noexcept {
    if (!playing_ || maxStreamedTiles_ == 0) {
        ProcessCellWork(NumericLimits<usize>::Max());
    }
}

void NavigationWorldSubsystem::OnStreamingBlocked() noexcept {
    if (!levelData_ || levelData_->cellWork.IsEmpty()) {
        return;
    }

    // Tick 밖에서 navmesh를 바꾸므로 비동기 경로 작업을 먼저 멈춘다(6.5절 ND31).
    StopAsyncQueries();
    ProcessCellWork(NumericLimits<usize>::Max());
}

bool NavigationWorldSubsystem::HasPendingLevelTiles() const noexcept {
    if (!levelData_) {
        return false;
    }

    for (const navigation::NavCellWork& work : levelData_->cellWork) {
        if (!work.detach) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
