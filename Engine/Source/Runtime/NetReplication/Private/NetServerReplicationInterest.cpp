#include "NetReplicationLog.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>

// 어느 연결이 객체를 받는지다(Docs/Design/GameNetworking 7.13절). 그룹, 소유, 레벨의 번호는 무엇도
// 이기지 못하는 문이고, 그 안에서 NetInterest가 거리로 거른다. 들고 나는 레코드의 상태를 바꾸는
// 곳은 NetServerReplication.cpp에 있다.
namespace rocks::net {

// NetInterest가 판정하는 동안 묻는 문이다. 읽기만 한다.
class NetServerReplication::Gates final : public NetInterestGates {
public:
    explicit Gates(const NetServerReplication& owner) noexcept : owner_(owner) {
    }

    bool IsOpen(uint32 connection, uint32 object) const noexcept override {
        const Slot& slot = owner_.slots_[object];
        if (slot.state != SlotState::Live || !owner_.LetsThrough(AudienceOf(slot), connection)) {
            return false;
        }

        if (slot.level == 0) {
            return true;
        }

        const Record* record = FindRecord(*owner_.ConnectionOf(connection), object);
        return record != nullptr && record->state != NetRecordState::None &&
               record->state != NetRecordState::Binding;
    }

    bool HasCells(uint32, uint32, bool) const noexcept override {
        return true; // NW8e에서 셀을 본다
    }

private:
    const NetServerReplication& owner_;
};

NetObjectAudience NetServerReplication::AudienceOf(const Slot& slot) noexcept {
    return NetObjectAudience{.filter = slot.filter,
                             .keepWhenOutOfScope = slot.keepWhenOutOfScope,
                             .owner = slot.owner,
                             .group = slot.group};
}

bool NetServerReplication::LetsThrough(const NetObjectAudience& audience,
                                       uint32 connection) const noexcept {
    return (audience.filter != NetObjectFilter::OwnerOnly || audience.owner == connection) &&
           (audience.group.IsNull() || groups_.IsMember(audience.group, connection));
}

bool NetServerReplication::Reaches(uint32 index, uint32 connection) const noexcept {
    const Slot& slot = slots_[index];
    return LetsThrough(AudienceOf(slot), connection) &&
           (slot.filter != NetObjectFilter::Spatial || slot.owner == connection ||
            interest_.IsNear(connection, index));
}

bool NetServerReplication::InScope(uint32 index, uint32 connection) const noexcept {
    return slots_[index].state == SlotState::Live && Reaches(index, connection);
}

void NetServerReplication::FollowFilter(uint32 index, const NetObjectAudience& before) noexcept {
    const bool isSpatial = slots_[index].filter == NetObjectFilter::Spatial;
    interest_.SetSpatial(index, isSpatial);
    if (!isSpatial || before.filter == NetObjectFilter::Spatial) {
        return;
    }

    // 판정하기 앞이라고 빼면 옆에 선 플레이어에게서도 없어졌다 다시 생긴다.
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1] && LetsThrough(before, number)) {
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
            LetsThrough(AudienceOf(slot), connection.number)) {
            continue;
        }

        connection.isToldRequired = true;
        Log::Warning(
            LogNetRepl,
            "Connection {Connection} needs object {Index} of {Type}, which it controls, "
            "watches or always receives, but the {Gate} of the object keeps it away",
            LogNumberOf(connection.number), index,
            table_->At(slot.parts[0].schema)->Schema().Name(),
            slot.filter == NetObjectFilter::OwnerOnly && slot.owner != connection.number
                ? StringView("owner-only filter (or a custom filter that is not available)")
                : StringView("group"));
    }
}

void NetServerReplication::JudgePass(const NetInterestPass& pass) noexcept {
    RequireNotSending();
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection && connection->checksRequired) {
            CheckRequired(*connection);
        }
    }

    interest_.Judge(pass, Gates(*this));
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (!connections_[number - 1]) {
            continue;
        }

        // 앞뒤의 차이가 아니라 범위와 레코드를 맞춘다. 물려받은 것은 bit가 바뀌지 않았어도 레코드가
        // 없을 수 있다. 이미 맞으면 두 함수는 아무것도 하지 않는다.
        interest_.VisitMarked(number, [&](uint32 index) noexcept {
            if (slots_[index].state != SlotState::Live) {
                return; // 끝내는 중인 것은 받던 연결이 마지막 값까지 받는다
            }

            if (Reaches(index, number)) {
                Enter(number, index);
            } else {
                Leave(number, index);
            }
        });
    }

    interest_.EndPass();
}

} // namespace rocks::net
