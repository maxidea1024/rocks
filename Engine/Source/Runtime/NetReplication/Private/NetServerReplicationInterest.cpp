#include "NetReplicationLog.h"
#include "NetStateTextParts.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <Platform/PlatformMath.h>

// 어느 연결이 객체를 받는지다(Docs/Design/GameNetworking 7.13절). 그룹, 소유, 레벨의 번호는 무엇도
// 이기지 못하는 문이고, 그 안에서 사용자 필터(NetServerReplicationFilters.cpp)와 NetInterest의
// 거리가 거른다. 들고 나는 레코드의 상태를 바꾸는 곳은 NetServerReplication.cpp에 있다.
namespace rocks::net {

// NetInterest가 판정하는 동안 묻는 문이다. 읽기만 한다.
class NetServerReplication::Gates final : public NetInterestGates {
public:
    explicit Gates(const NetServerReplication& owner) noexcept : owner_(owner) {
    }

    bool IsOpen(uint32 connection, uint32 object) const noexcept override {
        const Slot& slot = owner_.slots_[object];
        if (slot.state != SlotState::Live ||
            !owner_.LetsThrough(DoorsOf(slot), object, connection)) {
            return false;
        }

        if (slot.level == 0) {
            return true;
        }

        const Record* record = FindRecord(*owner_.ConnectionOf(connection), object);
        return record != nullptr && record->state != NetRecordState::None &&
               record->state != NetRecordState::Binding;
    }

    bool HasCells(uint32 connection, uint32 root, bool isKept) const noexcept override {
        // 모르면 새것을 막고 가까운 것은 둔다.
        const CellList* cells = CellsOf(owner_.slots_[root]);
        return cells != nullptr ? owner_.levels_->HasCells(connection, cells->levels.View(), isKept)
                                : isKept;
    }

private:
    const NetServerReplication& owner_;
};

NetObjectAudience NetServerReplication::AudienceOf(const Slot& slot) const noexcept {
    return NetObjectAudience{
        .filter = slot.filter,
        .keepWhenOutOfScope = slot.keepWhenOutOfScope,
        .owner = slot.owner,
        .group = slot.group,
        .custom = {.name = filters_.At(slot.custom).name, .data = slot.customData},
        .judgeAs = slot.judgeAs};
}

bool NetServerReplication::LetsThrough(const Doors& doors, uint32 index,
                                       uint32 connection) const noexcept {
    const bool isOwned = doors.owner == connection;
    const bool isFiltered = doors.filter == NetObjectFilter::OwnerOnly
                                ? !isOwned
                                : doors.filter == NetObjectFilter::Custom && !isOwned &&
                                      !IsAllowed(*ConnectionOf(connection), index);
    return !isFiltered && (doors.group.IsNull() || groups_.IsMember(doors.group, connection));
}

bool NetServerReplication::Reaches(uint32 index, uint32 connection) const noexcept {
    const Slot& slot = slots_[index];
    return LetsThrough(DoorsOf(slot), index, connection) &&
           (slot.filter != NetObjectFilter::Spatial || slot.owner == connection ||
            interest_.IsNear(connection, index));
}

bool NetServerReplication::InScope(uint32 index, uint32 connection) const noexcept {
    return slots_[index].state == SlotState::Live && Reaches(index, connection);
}

void NetServerReplication::FollowFilter(uint32 index, const Doors& before) noexcept {
    const NetObjectFilter filter = slots_[index].filter;
    if (filter == before.filter) {
        return;
    }

    const bool isSpatial = filter == NetObjectFilter::Spatial;
    const bool wasCustom = before.filter == NetObjectFilter::Custom;
    PutCustom(index, filter == NetObjectFilter::Custom);
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        Connection* connection = ConnectionOf(number);
        if (connection == nullptr) {
            continue;
        }

        // SetSpatial이 가까움을 지우기 앞에 본다. 새로 판정하기 앞이라고 빼면 옆에 선
        // 플레이어에게서도 없어졌다 다시 생긴다.
        const bool isReached = interest_.HasJudged(number) && interest_.IsSettled(index) &&
                               LetsThrough(before, index, number) &&
                               (before.filter != NetObjectFilter::Spatial ||
                                before.owner == number || interest_.IsNear(number, index));
        if (wasCustom) {
            interest_.SetLeaving(number, index, false);
        }

        // Custom이 아니면 아래에서만 읽는다.
        PutAllowed(*connection, index, isReached);
    }

    interest_.SetSpatial(index, isSpatial);
    for (uint32 number = 1; isSpatial && number <= connections_.Size(); ++number) {
        const Connection* connection = ConnectionOf(number);
        if (connection != nullptr && IsAllowed(*connection, index)) {
            interest_.Inherit(number, index);
        }
    }
}

bool NetServerReplication::IsSeenWith(NetObjectId child, NetObjectId parent) const noexcept {
    if (!IsRegistered(child) || !IsRegistered(parent)) {
        return false;
    }

    const Slot& inner = slots_[child.Index()];
    const Slot& outer = slots_[parent.Index()];
    // 그 레벨을 올리지 않은 연결에는 부모가 없다.
    if (outer.level != inner.level && IsInStreamedLevel(parent)) {
        return false;
    }

    if (outer.filter == NetObjectFilter::Always && outer.group.IsNull()) {
        return true;
    }

    // 범위에서 나간 자식이 남으면 부모도 남아야 한다.
    if ((!outer.group.IsNull() && inner.group != outer.group) ||
        (!outer.keepWhenOutOfScope && inner.keepWhenOutOfScope)) {
        return false;
    }

    const bool isOwnedAlike =
        inner.filter == NetObjectFilter::OwnerOnly && inner.owner == outer.owner;
    switch (outer.filter) {
    case NetObjectFilter::Always:
        return true;
    case NetObjectFilter::OwnerOnly:
        return isOwnedAlike;
    case NetObjectFilter::Custom:
        // 소유자는 필터의 답과 무관하게 받는다. 자식에게만 소유자가 있으면 그 연결은 부모 없이
        // 받는다.
        return inner.filter == NetObjectFilter::Custom
                   ? inner.judgeAs == outer.judgeAs && inner.custom == outer.custom &&
                         inner.customData == outer.customData &&
                         (inner.owner == 0 || inner.owner == outer.owner)
                   : isOwnedAlike && outer.owner != 0;
    case NetObjectFilter::Spatial: {
        // 한 묶음은 함께 들고 난다. 어느 연결이 지금 가까운지는 보지 않는다.
        const uint32 root = interest_.RootOf(parent.Index());
        return (root != 0 && interest_.RootOf(child.Index()) == root) ||
               (isOwnedAlike && outer.owner != 0);
    }
    }

    return false;
}

void NetServerReplication::CheckRequired(Connection& connection) noexcept {
    connection.checksRequired = false;
    for (uint32 index = 1; !connection.isToldRequired && index < slots_.Size(); ++index) {
        const Slot& slot = slots_[index];
        if (slot.state != SlotState::Live || !IsRequired(slot, connection, index) ||
            LetsThrough(DoorsOf(slot), index, connection.number)) {
            continue;
        }

        if (interest_.IsHeld(index)) {
            connection.checksRequired = true; // 아직 묻지 못했다
            continue;
        }

        StringBuilder<> gate(NetAllocator());
        if (slot.filter == NetObjectFilter::OwnerOnly && slot.owner != connection.number) {
            gate.Append("owner-only filter");
        } else if (slot.filter == NetObjectFilter::Custom && slot.owner != connection.number &&
                   !IsAllowed(connection, index)) {
            AppendFilterName(gate.Append("filter "), *registry_, filters_.At(slot.custom).name);
        } else {
            gate.Append("group");
        }

        connection.isToldRequired = true;
        Log::Warning(LogNetRepl,
                     "Connection {Connection} needs object {Index} of {Type}, which it controls, "
                     "watches or always receives, but the {Gate} of the object keeps it away",
                     LogNumberOf(connection.number), index,
                     table_->At(slot.parts[0].schema)->Schema().Name(), gate.View());
    }
}

Result<void> NetServerReplication::SetCells(uint32 root,
                                            Span<const NetServerLevelId> levels) noexcept {
    RequireNotSending();
    ROCKS_ASSERT(interest_.RootOf(root) == root && interest_.HasPlace(root));
    auto options = OptionsOf(slots_[root]);
    if (!options) {
        return Result<void>::Failure(options.Error());
    }

    CellList& cells = options.Value()->cells;
    if (auto grown = cells.levels.TryEnsureCapacity(levels.Size()); !grown) {
        return grown;
    }

    cells.levels.Clear();
    for (const NetServerLevelId level : levels) {
        (void)cells.levels.TryPushBack(level);
    }

    cells.place = interest_.PlaceOf(root);
    cells.version = cellVersion_;
    return Result<void>::Success();
}

void NetServerReplication::JudgePass(const NetInterestPass& pass, NetJobRunner* jobs) noexcept {
    RequireNotSending();
    EnterStage(NetStage::SendJudge);
    const bool hasCustoms = StartFilters();
    interest_.VisitCellRoots([this](uint32 root) noexcept {
        interest_.SetAwaitsCells(root,
                                 interest_.HasPlace(root) && CellsOf(slots_[root]) == nullptr);
    });
    levels_->AdvanceWaits(pass.watched);
    interest_.StartJudge(pass);

    // 나눠 돌 메모리가 없으면 혼자 한다. 하나의 것은 언제나 있다.
    NetJobRunner alone;
    NetJobRunner& runner = jobs != nullptr && TryReserveJudges(jobs->WorkerCount()) ? *jobs : alone;
    const Gates gates(*this);
    runner.Run(connections_.Size(), [&](usize at, uint32 worker) noexcept {
        Connection* connection = connections_[at].Get();
        if (connection == nullptr) {
            return;
        }

        connection->claim.Take("Two jobs of one send judged the same connection");
        if (hasCustoms) {
            FollowFilters(*connection, worker, pass.nowMs);
        }

        interest_.JudgeOne(connection->number, worker, gates);
    });
    if (stages_ != nullptr) {
        stages_->NoteWork(NetStage::SendJudge, runner.LastTimes());
    }

    interest_.FinishJudge();
    FinishFilters();
    // 막힌 것을 알리기 앞에 한다. 이번 패스에 열릴 것을 막혔다고 알리지 않게 한다.
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection && connection->checksRequired && !HasFailed(connection->number)) {
            CheckRequired(*connection);
        }
    }

    EnterStage(NetStage::SendApply);
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (!connections_[number - 1] || HasFailed(number)) {
            continue; // 곧 닫힌다. 반쯤 판정한 것을 따르지 않는다
        }

        // 앞뒤의 차이가 아니라 범위와 레코드를 맞춘다. 물려받은 것은 bit가 바뀌지 않았어도 레코드가
        // 없을 수 있다. 이미 맞으면 두 함수는 아무것도 하지 않는다.
        interest_.VisitMarked(number, [&](uint32 index) noexcept {
            if (slots_[index].state != SlotState::Live) {
                return; // 끝내는 중인 것은 받던 연결이 마지막 값까지 받는다
            }

            FollowScope(number, index, Reaches(index, number), NetScopeCause::Judged);
        });
        Connection& connection = *connections_[number - 1];
        connection.isJudged = true;
    }

    interest_.EndPass();
    // 하나씩 돌아가며 센다. 상태를 바꾸는 자리마다 고치면 하나만 빠져도 끝내 틀린 수가 된다.
    for (uint32 step = 0; step < connections_.Size(); ++step) {
        countedConnection_ = countedConnection_ % static_cast<uint32>(connections_.Size()) + 1;
        if (connections_[countedConnection_ - 1]) {
            CountScope(countedConnection_);
            break;
        }
    }
}

NetInterestWhy NetServerReplication::ExplainInterest(uint32 connection,
                                                     uint32 index) const noexcept {
    return interest_.Explain(connection, index, Gates(*this));
}

bool NetServerReplication::IsReceiving(const Record& record) noexcept {
    return (record.state == NetRecordState::Creating || record.state == NetRecordState::Present) &&
           !record.paused;
}

NetScopeCause NetServerReplication::JudgedCause(uint32 connection, uint32 index,
                                                bool isInScope) const noexcept {
    if (slots_[index].filter == NetObjectFilter::Custom) {
        return filters_.At(slots_[index].custom).filter != nullptr ? NetScopeCause::Filter
                                                                   : NetScopeCause::NoFilter;
    }

    const uint32 root = interest_.RootOf(index);
    const bool isBlocked = !isInScope && root != 0 && interest_.IsCellRequired(root) &&
                           !Gates(*this).HasCells(connection, root, true);
    return isBlocked ? NetScopeCause::Cells : NetScopeCause::Judged;
}

void NetServerReplication::FollowScope(uint32 connection, uint32 index, bool isInScope,
                                       NetScopeCause cause) noexcept {
    Connection& target = *ConnectionOf(connection);
    const bool wasReceiving = IsReceiving(*FindRecord(target, index));
    if (isInScope) {
        Enter(connection, index);
    } else {
        Leave(connection, index);
    }

    const bool isReceiving = IsReceiving(*FindRecord(target, index));
    if (isReceiving == wasReceiving || !target.isJudged || !interest_.IsSettled(index)) {
        return;
    }

    ++(isReceiving ? target.counts.entered : target.counts.left);
    target.history.Add({.pass = revision_,
                        .object = NetObjectId(index, slots_[index].generation),
                        .entered = isReceiving,
                        .cause = cause == NetScopeCause::Judged
                                     ? JudgedCause(connection, index, isInScope)
                                     : cause});
}

void NetServerReplication::CountScope(uint32 connection) noexcept {
    Connection& target = *ConnectionOf(connection);
    target.counts.scope = 0;
    target.counts.leaving = 0;
    for (usize word = 0; word < target.known.Size(); ++word) {
        for (uint64 bits = target.known[word]; bits != 0; bits &= bits - 1) {
            const uint32 index = static_cast<uint32>(word * WordBits) +
                                 platform::PlatformMath::CountTrailingZeros64(bits);
            if (slots_[index].state == SlotState::Live && IsReceiving(RecordOf(target, index))) {
                ++target.counts.scope;
                target.counts.leaving += IsLeaving(connection, index) ? 1 : 0;
            }
        }
    }
}

NetLinkCounts NetServerReplication::LinkCounts(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    RequireReadable(target);
    if (target == nullptr) {
        return {};
    }

    NetLinkCounts counts = target->counts;
    counts.unsentPasses = revision_ - target->queuedRevision;
    return counts;
}

bool NetServerReplication::IsLeaving(uint32 connection, uint32 index) const noexcept {
    return slots_[index].owner != connection && interest_.IsLeaving(connection, index);
}

const NetScopeHistory* NetServerReplication::ScopeHistoryOf(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    RequireReadable(target);
    return target != nullptr ? &target->history : nullptr;
}

bool NetServerReplication::MatchesScope(uint32 connection, NetObjectId id) const noexcept {
    const Connection* target = ConnectionOf(connection);
    RequireReadable(target);
    const uint32 index = id.Index();
    if (target == nullptr || HasFailed(connection) || id.IsNull() || !(IdAt(index) == id) ||
        slots_[index].state != SlotState::Live) {
        return true;
    }

    const Record* record = FindRecord(*target, index);
    const NetRecordState state = record != nullptr ? record->state : NetRecordState::None;
    const bool isReceiving = record != nullptr && IsReceiving(*record);
    // 레벨에 놓인 객체는 레벨의 번호가 도착해야 보낸다.
    const bool isBinding = slots_[index].level != 0 &&
                           (state == NetRecordState::None || state == NetRecordState::Binding);
    return Reaches(index, connection) ? isReceiving || isBinding : !isReceiving;
}

} // namespace rocks::net
