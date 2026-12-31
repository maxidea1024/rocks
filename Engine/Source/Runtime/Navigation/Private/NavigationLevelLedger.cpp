// 편입한 레벨의 데이터 장부다(Docs/Design/Navigation 12.7.5절 NV12b1): 적기, byte 쥐고 놓기, 나중에
// 켠 agent의 몫 붙이기, 데이터가 빠진 레벨 알리기.
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavLevelLedger.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavigationAllocator.h>
#include <World/LevelTransform.h>

namespace rocks {

using navigation::AgentNamed;
using navigation::IsCellLevel;
using navigation::LevelAssetOf;
using navigation::NavLedgerData;
using navigation::WithAgentName;

namespace {

// level이 이 데이터를 붙일 수 있을 때의 종류다.
NavLedgerData LedgerDataOf(World& world, ObjectHandle level, const NavLevelData& data) noexcept {
    const bool cell = IsCellLevel(world, level);
    switch (data.Kind()) {
    case NavLevelDataKind::Cell:
        return cell ? NavLedgerData::Cell : NavLedgerData::None;
    case NavLevelDataKind::Main:
        if (level != world.MainLevel()) {
            return NavLedgerData::None;
        }

        break;
    case NavLevelDataKind::Whole:
        break;
    }

    if (cell) {
        return NavLedgerData::None;
    }

    if (navigation::HasNoArea(data.Agents())) {
        return NavLedgerData::NoArea;
    }

    return data.Kind() == NavLevelDataKind::Main ? NavLedgerData::Main : NavLedgerData::Whole;
}

} // namespace

bool NavigationWorldSubsystem::RecordLevel(ObjectHandle level, LevelNavigationData& data) noexcept {
    navigation::NavLevelLedger& ledger = *ledger_;
    navigation::NavLedgerLevel entry;
    entry.level = level;
    entry.order = ledger.nextOrder++;
    if (!data.IsEmpty() && !navigation::IsMovedLevel(*world_, level)) {
        if (Result<NavLevelData> opened = NavLevelData::OpenFrame(data.Bytes()); opened) {
            entry.data = LedgerDataOf(*world_, level, opened.Value());
            const bool usable = entry.HasArea() || entry.data == NavLedgerData::Cell;
            for (usize i = 0; usable && i < agents_.Size(); ++i) {
                for (const NavLevelAgent& one : opened.Value().Agents()) {
                    Result<bool> named = AgentNamed(agentNames_, agents_[i].name, one.name);
                    entry.agents |= named && named.Value() ? uint32{1} << i : 0u;
                }
            }
        }
    }

    const bool holds = entry.agents != 0;
    if (!ledger.levels.TryPushBack(Move(entry))) {
        Log::Warning(navigation::LogNavigation,
                     "Level {Level} could not be recorded (OutOfMemory); its navigation data is "
                     "not used",
                     LevelAssetOf(*world_, level));
        return false;
    }

    if (holds) {
        ledger.levels[ledger.levels.Size() - 1].bytes = Move(data);
    }

    return true;
}

bool NavigationWorldSubsystem::UsesLevelData(ObjectHandle except) const noexcept {
    if (!levelData_ || !ledger_) {
        return false;
    }

    for (const navigation::NavLedgerLevel& entry : ledger_->levels) {
        if (entry.HasArea() && (entry.agents & enabledAgents_) != 0 && entry.level != except) {
            return true;
        }
    }

    return false;
}

void NavigationWorldSubsystem::ForgetLevelData(ObjectHandle level) noexcept {
    if (navigation::NavLedgerLevel* entry = ledger_->Find(level)) {
        entry->data = NavLedgerData::None;
        entry->agents = 0;
        entry->bytes.Release();
    }
}

void NavigationWorldSubsystem::ForgetBuiltShares(uint32 kept) noexcept {
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        // byte를 놓은 레벨은 붙일 것이 없다. 그 영역은 형상으로 지은 navmesh가 덮는다.
        entry.agents &= entry.bytes.IsEmpty() ? 0u : ~kept;
        if (entry.agents == 0 && entry.data != NavLedgerData::NoArea) {
            ForgetLevelData(entry.level);
        }
    }
}

bool NavigationWorldSubsystem::HoldsLevelData(uint32 agents) const noexcept {
    for (const navigation::NavLedgerLevel& entry : ledger_->levels) {
        if (entry.HasArea() && (entry.agents & agents) != 0 && !entry.bytes.IsEmpty()) {
            return true;
        }
    }

    return false;
}

void NavigationWorldSubsystem::ForgetStreamedLevels(ObjectHandle main) noexcept {
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        if (entry.level != main &&
            (entry.data == NavLedgerData::Main || entry.data == NavLedgerData::Cell)) {
            ForgetLevelData(entry.level);
        }
    }
}

void NavigationWorldSubsystem::ReleaseUnusedBytes(navigation::NavLedgerLevel& entry) noexcept {
    // 플레이 전과 새 맵의 시작을 기다리는 동안에는 설정이 아직 바뀔 수 있다. 빌린 byte는 메모리를
    // 더 쓰지 않는다.
    if (!playing_ || startPending_ || !entry.bytes.IsOwned()) {
        return;
    }

    // 켜진 agent의 몫은 이미 붙었거나 붙일 수 없는 것이다. 프로젝트가 막은 클라이언트는 어떤
    // 설정으로도 켜지지 않는다. 줄에 있는 셀은 이 byte를 보고 있다.
    const bool blocked = !allowClientSideNavigation_ && !world_->HasAuthority();
    const bool needed = levelData_ && (FindCellAttach(entry.level) != nullptr ||
                                       (!blocked && (entry.agents & ~enabledAgents_) != 0));
    if (!needed) {
        entry.bytes.Release();
    }
}

void NavigationWorldSubsystem::ReleaseUnusedLevelBytes() noexcept {
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        ReleaseUnusedBytes(entry);
    }
}

void NavigationWorldSubsystem::MarkLevelsWithoutData() noexcept {
    if (!levelData_) {
        return;
    }

    // 코드로 만든 레벨은 저장 데이터가 없는 것이 보통이다.
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        entry.waiting = entry.waiting || (entry.data == NavLedgerData::None &&
                                          !LevelAssetOf(*world_, entry.level).IsNull() &&
                                          !IsCellLevel(*world_, entry.level));
    }
}

void NavigationWorldSubsystem::OnLevelDataStarted() noexcept {
    // 처음 붙은 데이터가 형상 빌드를 대신하므로, 앞서 데이터 없이 편입한 레벨은 이제 구멍이다.
    // 꺼진 agent의 데이터만 있는 레벨은 시작할 때까지 기다린다.
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        if (entry.waiting && !entry.HasArea()) {
            entry.waiting = false;
            WarnLevelWithoutData(entry.level);
        }
    }

    // 형상 빌드 재시도는 Rebuild가 거부하므로 그친다.
    if (fullRebuildRequested_ || buildRetrying_) {
        Log::Info(navigation::LogNavigation,
                  "Level navigation data is attached; the pending navmesh build from level "
                  "geometry is cancelled");
        fullRebuildRequested_ = false;
        buildRetrying_ = false;
    }
}

void NavigationWorldSubsystem::WarnWaitingLevels() noexcept {
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        if (entry.waiting) {
            entry.waiting = false;
            WarnLevelWithoutData(entry.level);
        }
    }
}

void NavigationWorldSubsystem::AttachRecordedLevels(uint32 agents, ObjectHandle except) noexcept {
    if (!levelData_) {
        return;
    }

    // 붙이는 동안 장부에 레벨이 들고 나지 않는다.
    for (navigation::NavLedgerLevel& entry : ledger_->levels) {
        if (entry.data == NavLedgerData::NoArea || entry.level == except) {
            continue;
        }

        const bool cell = entry.data == NavLedgerData::Cell;
        const uint32 had = entry.agents;
        const uint32 present = had & agents;
        // 알리기를 미룬 레벨은 계속 켜져 있던 agent에 대해서도 지금 알린다.
        const uint32 told = entry.waiting ? enabledAgents_ : agents;
        const bool held = !entry.bytes.IsEmpty();
        if (present != 0 && held && cell) {
            AttachCell(entry.level, entry.bytes.Bytes(), present);
        } else if (present != 0 && held) {
            AttachLevelAgentsLater(entry.level, present);
        }

        // 막 형상으로 지은 navmesh에는 이 레벨의 영역도 들어 있다.
        if (geometryBuilt_) {
            continue;
        }

        if (!playing_) {
            // 시작하기 전에는 설정이 또 바뀔 수 있다. 하나라도 붙은 레벨만 지금 알린다.
            if (entry.HasArea() && (entry.agents & enabledAgents_) == 0) {
                entry.waiting = true;
                continue;
            }

            if (!entry.HasArea()) {
                continue;
            }
        } else if (entry.data == NavLedgerData::None &&
                   (LevelAssetOf(*world_, entry.level).IsNull() ||
                    IsCellLevel(*world_, entry.level))) {
            continue;
        }

        for (usize i = 0; i < agents_.Size(); ++i) {
            const uint32 bit = uint32{1} << i;
            if ((told & bit) == 0) {
                continue;
            }

            // 주 데이터가 붙지 않은 agent의 셀은 주 Level에서 알렸다. 셀에 몫이 없는 것은 tile이
            // 없는 것이다.
            const bool released = (present & bit) != 0 && !held;
            const bool missing = (had & bit) == 0 && !cell;
            if (missing || (released && (!cell || StreamsCells(i)))) {
                entry.waiting = false;
                WarnLevelLacksAgent(entry.level, i, released);
            }
        }
    }
}

void NavigationWorldSubsystem::AttachLevelAgentsLater(ObjectHandle level, uint32 agents) noexcept {
    navigation::NavLevelDataState& state = *levelData_;
    navigation::NavLedgerLevel& entry = *ledger_->Find(level);
    const AssetId asset = LevelAssetOf(*world_, level);
    Result<NavLevelData> opened = NavLevelData::Open(entry.bytes.Bytes());
    if (!opened) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be opened ({Error}); rebuild the "
                     "level's navigation data",
                     asset, ErrorCodeName(opened.Error()));
        ForgetLevelData(level);
        return;
    }

    // 붙이지 못한 몫은 뺀다. 남겨 두면 붙은 tile이 없는데도 데이터 World로 보아 형상으로 짓지
    // 않는다.
    auto dropShares = [&]() noexcept {
        entry.agents &= ~agents;
        if (entry.agents == 0) {
            ForgetLevelData(level);
        }
    };
    const Span<const NavLevelAgent> agentData = opened.Value().Agents();
    Array<usize> matched(NavigationAllocator());
    if (!MatchLevelAgents(level, agentData, matched)) {
        dropShares();
        return;
    }

    // 자리를 먼저 잡아 tile을 붙인 뒤에는 기록이 실패하지 않게 한다.
    bool reserved = state.levels.Reserve(state.levels.Count() + 1).IsOk();
    if (reserved && !state.levels.Contains(level)) {
        navigation::NavAttachedLevel fresh;
        fresh.asset = asset;
        reserved = state.levels.Insert(level, Move(fresh)).IsOk();
    }

    navigation::NavAttachedLevel* record = state.levels.Find(level);
    if (!reserved || record == nullptr ||
        !record->parts.TryReserve(record->parts.Size() + agentData.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be attached (OutOfMemory)", asset);
        dropShares();
        return;
    }

    for (usize k = 0; k < agentData.Size(); ++k) {
        const usize agent = matched[k];
        if (agent == agents_.Size() || ((agents >> agent) & 1u) == 0 ||
            agentData[k].boxes.IsEmpty()) {
            continue;
        }

        if (AttachMatchedAgent(level, opened.Value().Kind(), agentData[k], agent, entry.order,
                               *record)) {
            entry.waiting = false;
        } else {
            entry.agents &= ~(uint32{1} << agent);
        }
    }

    if (entry.agents == 0) {
        ForgetLevelData(level);
    }
}

void NavigationWorldSubsystem::WarnLevelLacksAgent(ObjectHandle level, usize agent,
                                                   bool released) noexcept {
    const AssetId asset = LevelAssetOf(*world_, level);
    const StringView problem = released ? StringView("was released before it was needed again by")
                                        : StringView("has no data for");
    const StringView fix = released ? StringView("load the level again")
                                    : StringView("rebuild and save the level's navigation data");
    Result<void> named =
        WithAgentName(agentNames_, agents_[agent].name, [&](StringView name) noexcept {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} {Problem} supported agent '{Agent}'; "
                         "that agent has no navmesh in the level's area ({Fix})",
                         asset, problem, name, fix);
        });
    if (!named) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} {Problem} supported agent #{Agent}; that "
                     "agent has no navmesh in the level's area ({Fix})",
                     asset, problem, agent, fix);
    }
}

} // namespace rocks
