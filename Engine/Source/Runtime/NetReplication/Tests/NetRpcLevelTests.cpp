#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <TestSupport/NFailAllocator.h>

// 받은 RPC가 시작 처리를 기다리는 동안 레벨이 없어지거나 번호가 다시 쓰이는 때다
// (Docs/Design/GameNetworking 8.15절의 "받는 쪽이 미룬 객체를 두는 법").
namespace rocks::net::test::net_rpc_level_tests_file {

using namespace reflection_fixture;

namespace {

constexpr uint32 Speaker = 1;

// 레벨 1의 구성원에 RPC를 받는 부분이 달렸다. isPlain이면 레벨에 없는 객체다. 받는 쪽은 아직
// 아무것도 시작하지 않았다.
struct WaitingLevel {
    explicit WaitingLevel(ReplicationTypes& types, bool isPlain = false) noexcept
        : rig(types, {.maxObjects = 6}), part(rig.server.Make<RpcEvents>()) {
        rig.server.replication.Rpcs().Configure({}, &rig.server.stats);
        if (isPlain) {
            const auto made =
                rig.server.replication.Register({.root = part.Handle()}, rig.server.context);
            REQUIRE(made);
            id = made.Value();
        } else {
            rig.Open(1);
            serial = rig.Load(1);
            rig.Exchange();
            id = rig.IdOf(1, Speaker);
            CHECK(rig.server.replication.AddSubobject(id, part.Handle(), rig.server.context));
        }

        rig.Exchange();
        REQUIRE(rig.client.replication.PartCount(id) != 0);
        mine = rig.client.Get<RpcEvents>(id, rig.client.replication.PartCount(id) - 1);
        REQUIRE(mine != nullptr);
        mine->hook = [](RpcEvents&, int32 value, void* user) noexcept {
            auto& self = *static_cast<WaitingLevel*>(user);
            ++self.heard;
            self.last = value;
        };
        mine->hookUser = this;
        rig.client.host.playing = false;
        Tell(1);
        rig.Exchange(1);
        CHECK((rig.client.replication.WaitingRpcCount() == 1 && heard == 0));
    }

    ~WaitingLevel() {
        rig.client.replication.EndRpcs(rig.client.context, NetRpcDrop::WorldEnded);
        CHECK(rig.client.replication.WaitingRpcCount() == 0);
        const auto& stats = rig.client.stats;
        uint64 drops = 0;
        for (uint32 why = 0; why <= static_cast<uint32>(NetRpcDrop::WorldEnded); ++why) {
            drops += Drops(static_cast<NetRpcDrop>(why));
        }

        CHECK(stats.Total(StatRpcReceived) ==
              stats.Total(StatRpcExecuted) + stats.Total(StatRpcEmpty) + drops);
    }

    void Tell(int32 value) noexcept {
        const NetObjectPart* known =
            rig.server.replication.PartOf(rig.server.replication.FindReference(part.Handle()));
        REQUIRE(known != nullptr);
        const Span<const NetRpcSchema> rpcs =
            rig.server.replication.Table().At(known->schema)->Rpcs();
        uint32 number = 0;
        while (number < rpcs.Size() && rpcs[number].FullName() != "RpcEvents::Tell") {
            ++number;
        }

        REQUIRE(number < rpcs.Size());
        const void* const arguments[] = {&value};
        CHECK(rig.server.replication.Rpcs().Submit(part.Handle(), number, arguments, 0).drop ==
              NetRpcDrop::None);
    }

    // 서버가 그 구성원을 없애거나 복제를 끊고, 받는 쪽이 그것을 듣는다.
    void End(bool destroys) noexcept {
        if (destroys) {
            rig.server.replication.Unregister(id);
        } else {
            rig.server.replication.StopReplication(id, rig.server.context);
        }

        rig.Exchange();
        CHECK((rig.client.host.destroyed == 0 && rig.client.host.detached == 0));
        CHECK(rig.client.replication.WaitingRpcCount() == 1);
    }

    void Start() noexcept {
        rig.client.host.playing = true;
        rig.client.replication.RunRpcs(rig.client.context);
        CHECK(rig.client.replication.WaitingRpcCount() == 0);
    }

    uint64 Drops(NetRpcDrop why) const noexcept {
        const NetStat* stat = FindRpcDropStat(NetRpcStage::Receive, why);
        return stat != nullptr ? rig.client.stats.Total(*stat) : 0;
    }

    LevelRig rig;
    RootRef<RpcEvents> part;
    uint32 serial = 0;
    NetObjectId id{};
    RpcEvents* mine = nullptr;
    uint32 heard = 0;
    int32 last = 0;
};

} // namespace

// 아무 일도 없으면 시작한 뒤에 돌고, 그다음에 없애거나 놓는다.
TEST(NetRpcLevel_MembersEndAfterTheirCalls) {
    ReplicationTypes types;
    for (const bool destroys : {true, false}) {
        WaitingLevel level(types);
        level.End(destroys);
        level.Start();
        CHECK((level.heard == 1 && level.last == 1));
        CHECK(level.rig.client.host.destroyed == (destroys ? 1 : 0));
        CHECK(level.rig.client.host.detached == (destroys ? 0 : 1));
    }
}

// 이쪽이 레벨을 내린다. 객체도 없어지므로 들을 것이 없다. 번호는 바로 비워도 된다.
TEST(NetRpcLevel_UnloadingEndsTheWait) {
    ReplicationTypes types;
    for (const uint32 end : {0u, 1u, 2u}) {
        WaitingLevel level(types);
        if (end != 0) {
            level.End(end == 1);
        }

        level.rig.Unload(level.serial);
        level.rig.Exchange();
        level.Start();
        CHECK((level.heard == 0 && level.Drops(NetRpcDrop::NoObject) == 1));
        CHECK(level.rig.client.replication.ObjectCount() == 0);
        // 다시 올리면 처음부터다.
        level.rig.client.host.playing = true;
        level.serial = level.rig.Load(1);
        level.rig.Exchange();
        CHECK(level.rig.client.replication.WaitingRpcCount() == 0);
    }
}

// 서버가 레벨을 닫는다. 이쪽의 레벨은 남아 있다. 없앨 것은 그때 없애고, 남는 것은 듣는다.
TEST(NetRpcLevel_ClosingKeepsWhatStays) {
    ReplicationTypes types;
    for (const uint32 end : {0u, 1u, 2u}) {
        WaitingLevel level(types);
        if (end != 0) {
            level.End(end == 1);
        }

        level.rig.Shut(1);
        level.rig.Exchange();
        CHECK(level.rig.client.replication.ObjectCount() == 0);
        CHECK(level.rig.client.host.destroyed == (end == 1 ? 1 : 0));
        level.Start();
        CHECK(level.heard == (end == 1 ? 0 : 1));
        CHECK(level.Drops(NetRpcDrop::NotStarted) == (end == 1 ? 1 : 0));
        CHECK(level.Drops(NetRpcDrop::NoObject) == 0);
    }
}

// 레벨에 없던 객체의 번호를 서버가 레벨의 구성원에게 준다.
TEST(NetRpcLevel_BlocksReuseTheNumber) {
    ReplicationTypes types;
    for (const bool destroys : {true, false}) {
        WaitingLevel level(types, true);
        level.End(destroys);
        // 남은 번호가 모두 필요하다.
        level.rig.Open(2, {.members = 5});
        const uint32 second = level.rig.Load(2, {.members = 5});
        level.rig.Exchange();
        bool reused = false;
        for (uint32 member = 0; member < 5; ++member) {
            const NetObjectId next = level.rig.IdOf(2, member);
            reused = reused || next.Index() == level.id.Index();
            CHECK(level.rig.client.replication.Find(next) == level.rig.Placed(second, member));
        }

        REQUIRE(reused);
        CHECK(level.rig.client.host.destroyed == (destroys ? 1 : 0));
        CHECK(level.rig.client.host.detached == (destroys ? 0 : 1));
        level.Start();
        CHECK(level.heard == (destroys ? 0 : 1));
        CHECK(level.Drops(NetRpcDrop::NotStarted) == (destroys ? 1 : 0));
    }
}

// 서버가 구성원의 복제를 껐다 켜서 같은 객체가 새 번호를 받는다. 앞 번호로 온 것이 메모리가 없어
// 돌지 못하면 새 번호로 온 것도 기다린다.
TEST(NetRpcLevel_RestartedMembersKeepTheOrder) {
    ReplicationTypes types;
    rocks::test::NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    uint32 postponed = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 60; ++attempt) {
        WaitingLevel level(types);
        level.End(false);
        const NetObjectId next = level.rig.AddLate(*level.rig.FindOpen(1), Speaker);
        level.rig.Exchange();
        CHECK(next != level.id);
        NetClientReplication& client = level.rig.client.replication;
        REQUIRE(client.Find(next) == level.rig.Placed(level.serial, Speaker));
        CHECK(level.rig.server.replication.AddSubobject(next, level.part.Handle(),
                                                        level.rig.server.context));
        level.rig.Exchange();
        RpcEvents* again = level.rig.client.Get<RpcEvents>(next, client.PartCount(next) - 1);
        REQUIRE(again != nullptr);
        again->hook = level.mine->hook;
        again->hookUser = &level;
        level.Tell(2);
        level.rig.Exchange(1);
        REQUIRE((client.WaitingRpcCount() == 2 && level.heard == 0));

        level.rig.client.host.playing = true;
        failing.FailOnAttempt(attempt);
        client.RunRpcs(level.rig.client.context);
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        // 앞의 것이 남았으면 뒤의 것도 남는다.
        CHECK((client.WaitingRpcCount() + level.heard == 2 && level.last == int32(level.heard)));
        postponed += level.heard == 0 ? 1 : 0;
        client.RunRpcs(level.rig.client.context);
        CHECK((level.heard == 2 && level.last == 2 && client.WaitingRpcCount() == 0));
    }

    CHECK((finished && postponed >= 1));
}

} // namespace rocks::net::test::net_rpc_level_tests_file
