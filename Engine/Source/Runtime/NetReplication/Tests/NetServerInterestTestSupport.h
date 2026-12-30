#pragma once

#include "NetLevelTestSupport.h"
#include "NetRpcEventTestSupport.h"

#include <NetReplication/NetInterest.h>

// 거리로 거르는 객체를 서버의 복제와 RPC에 잇는 시험
// 도구다(Docs/Design/GameNetworking 7.12–7.17절).
namespace rocks::net::test::server_interest {

inline constexpr double Range = 1'000.0;
inline constexpr double Away = 100'000.0;

// 한 패스가 100 ms라 모든 패스가 전체 판정이고, 멀어진 것은 세 패스째에 나간다.
class InterestBed {
public:
    using Object = RpcEventBed::Object;

    explicit InterestBed(ReplicationTypes& types, uint32 clients = 2,
                         const NetServerReplicationDesc& desc = {}) noexcept
        : bed(types, {.clients = clients, .server = desc}) {
        for (uint32 at = 0; at < clients; ++at) {
            View(at, at == 0 ? 0.0 : Away);
        }
    }

    NetServerReplication& Server() noexcept {
        return bed.server.replication;
    }

    NetInterest& Interest() noexcept {
        return Server().Interest();
    }

    void View(uint32 at, double x) noexcept {
        const Vec3d views[] = {{x, 0.0, 0.0}};
        Interest().SetViews(bed.Connection(at), views);
    }

    // Spatial로 바꾸거나 등록한 객체의 묶음과 자리다.
    void Place(NetObjectId id, double x, NetObjectId root = {}) noexcept {
        const uint32 index = id.Index();
        Interest().SetRange(index, Range, true);
        Interest().SetRoot(index, root.IsNull() ? index : root.Index());
        CHECK(Interest().SetPlace(index, {x, 0.0, 0.0}, false));
    }

    Object Spawn(double x, const RpcEventObjectDesc& given = {}) noexcept {
        RpcEventObjectDesc desc = given;
        desc.filter = NetObjectFilter::Spatial;
        desc.sync = false;
        Object object = bed.Add(desc);
        Place(object.id, x);
        return object;
    }

    void SetFilter(NetObjectId id, NetObjectFilter filter, bool keep = false) noexcept {
        CHECK(Server().SetFilter(id, filter, keep));
    }

    NetRecordState State(NetObjectId id, uint32 at = 0) noexcept {
        return Server().RecordState(bed.Connection(at), id);
    }

    bool Has(NetObjectId id, uint32 at = 0) noexcept {
        const NetRecordState state = State(id, at);
        return state == NetRecordState::Creating || state == NetRecordState::Present;
    }

    void Sync(uint32 passes = 1) noexcept {
        for (; passes != 0; --passes) {
            (void)bed.Sync();
        }
    }

    RpcEventBed bed;
};

// 레벨의 구성원 넷이 Spatial이다. 셋은 시점 옆에 있고 마지막은 멀다.
struct SpatialLevel {
    explicit SpatialLevel(ReplicationTypes& types) noexcept : rig(types) {
        level = &rig.Open(1);
        for (uint32 member = 0; member < 4; ++member) {
            ids[member] = rig.IdOf(1, member);
            CHECK(rig.server.replication.SetFilter(ids[member], NetObjectFilter::Spatial, false));
            Place(member, member == 3 ? Away : 0.0);
        }

        const Vec3d views[] = {{0.0, 0.0, 0.0}};
        rig.server.replication.Interest().SetViews(rig.connection, views);
    }

    void Place(uint32 member, double x) noexcept {
        NetInterest& interest = rig.server.replication.Interest();
        const uint32 index = ids[member].Index();
        interest.SetRange(index, Range, true);
        interest.SetRoot(index, index);
        CHECK(interest.SetPlace(index, {x, 0.0, 0.0}, false));
    }

    LevelRig rig;
    ServerLevel* level;
    NetObjectId ids[4];
};

} // namespace rocks::net::test::server_interest
