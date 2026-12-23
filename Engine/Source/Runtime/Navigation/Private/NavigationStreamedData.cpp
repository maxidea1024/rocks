// 셀로 나눈 레벨 navigation 데이터의 붙이기·떼기다(Docs/Design/Navigation 8.6절 NV9b — 주 데이터와
// 셀 데이터 맞추기, 좌표마다 job 버리기).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDynamicState.h"
#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavLinkTable.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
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

void NavigationWorldSubsystem::DropStreamedData() noexcept {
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

    for (usize agent = 0; agent < state.agents.Size(); ++agent) {
        // 떼면 같은 Level을 가진 다른 agent의 기록도 함께 비워진다.
        const ObjectHandle owner = state.agents[agent].streamed.level;
        if (!owner.IsNull()) {
            DetachRecordedLevel(owner);
        }
    }
}

void NavigationWorldSubsystem::ForgetEarlierMap(ObjectHandle main) noexcept {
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

void NavigationWorldSubsystem::AttachCell(ObjectHandle level, Span<const uint8> data) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    const AssetId asset = navigation::LevelAssetOf(*world_, level);
    const int32 cell = navigation::CellIndexOf(*world_, level);
    Result<NavLevelData> opened = NavLevelData::Open(data);
    if (!opened) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} could not be "
                     "opened ({Error}); the cell has no navmesh",
                     cell, asset, ErrorCodeName(opened.Error()));
        return;
    }

    if (opened.Value().Kind() != NavLevelDataKind::Cell) {
        Log::Warning(navigation::LogNavigation,
                     "Streaming cell {Cell} of level {Level} has navigation data that is not cell "
                     "data; the cell has no navmesh",
                     cell, asset);
        return;
    }

    const Span<const NavLevelAgent> agentData = opened.Value().Agents();
    Array<usize> matched(NavigationAllocator());
    if (!MatchLevelAgents(level, agentData, matched)) {
        return;
    }

    // 기록 자리를 먼저 잡아 tile을 붙인 뒤에는 기록이 실패하지 않게 한다.
    navigation::NavAttachedLevel record;
    record.cell = true;
    if (!state.levels.Reserve(state.levels.Count() + 1) ||
        !record.parts.TryReserve(agentData.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} could not be "
                     "attached (OutOfMemory)",
                     cell, asset);
        return;
    }

    for (usize k = 0; k < agentData.Size(); ++k) {
        // 지원하지 않는 agent와 주 데이터를 버린 agent는 주 Level을 붙일 때 알렸다.
        const usize agent = matched[k];
        if (agent == agents_.Size() || state.agents[agent].streamed.level.IsNull()) {
            Log::Debug(navigation::LogNavigation,
                       "Streaming cell {Cell} of level {Level} has navigation data for agent "
                       "'{Agent}', which has no data in the main level; it is skipped",
                       cell, asset, agentData[k].name);
            continue;
        }

        navigation::NavLevelAgentPart part;
        if (AttachCellAgent(level, agentData[k], agent, part)) {
            (void)record.parts.TryPushBack(Move(part));
        }
    }

    if (record.parts.IsEmpty()) {
        return;
    }

    if (!state.levels.Insert(level, Move(record))) {
        // 자리를 잡았으므로 오지 않는다. 오면 붙인 tile을 되돌린다(record는 그대로다).
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} could not be "
                     "recorded; detaching it",
                     cell, asset);
        DetachLevel(level, record);
    }
}

bool NavigationWorldSubsystem::AttachCellAgent(ObjectHandle level, const NavLevelAgent& data,
                                               usize agent,
                                               navigation::NavLevelAgentPart& part) noexcept {
    const navigation::NavStreamedAgent& main = levelData_->agents[agent].streamed;
    const AssetId asset = navigation::LevelAssetOf(*world_, level);
    const int32 cell = navigation::CellIndexOf(*world_, level);
    if (!(data.fingerprint == main.fingerprint) || !(data.origin == main.origin) ||
        data.tileWidth != main.tileWidth) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} (agent {Agent}) "
                     "does not match the data of the main level; it is dropped (cook the level "
                     "again)",
                     cell, asset, agent);
        return false;
    }

    Array<NavTileData> tiles(NavigationAllocator());
    if (!MakeLevelTiles(level, data, agent, tiles)) {
        return false;
    }

    for (const NavTileData& tile : tiles) {
        if (!main.coords.Contains(navigation::TileKeyOf(tile.Coord()))) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of streaming cell {Cell} of level {Level} (agent "
                         "{Agent}) has tile ({X}, {Y}) that the main level does not list; the "
                         "data is dropped (cook the level again)",
                         cell, asset, agent, tile.Coord().x, tile.Coord().y);
            return false;
        }
    }

    usize attachable = 0;
    if (!part.tiles.TryReserve(tiles.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of streaming cell {Cell} of level {Level} (agent {Agent}) "
                     "could not be attached (OutOfMemory)",
                     cell, asset, agent);
        return false;
    }

    if (!GrowForLevelTiles(level, agent, tiles.View(), attachable)) {
        return false;
    }

    // 짓는 중인 결과가 붙일 tile을 덮지 않게 한다. agent 전체 세대는 올리지 않는다(8.6절).
    for (usize i = 0; i < attachable; ++i) {
        DiscardTileJob(agent, tiles[i].Coord());
    }

    part.agent = agent;
    StackLevelTiles(level, agent, Span<NavTileData>(tiles.Data(), attachable), part);
    return !part.tiles.IsEmpty();
}

} // namespace rocks
