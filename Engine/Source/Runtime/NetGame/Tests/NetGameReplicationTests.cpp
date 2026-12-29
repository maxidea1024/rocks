#include "NetGameTestSupport.h"

#include <Core/Containers/Array.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyPath.h>
#include <World/ActorReplication.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 서버의 World 복제와 세션을 잇는 규칙의 시험이다(Docs/Design/GameNetworking 6.23절).
namespace rocks::net::test::net_game_replication_tests_file {

using namespace net_game;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedItem;

namespace {

uint32 OwnerOf(Table& table, ObjectHandle actor) noexcept {
    NetServerReplication* replication = table.Host().ServerReplication();
    CHECK(replication != nullptr);
    return replication != nullptr ? replication->OwnerOf(replication->Find(actor)) : 0;
}

} // namespace

// 접속한 사람은 있던 것과 새로 생긴 것을 받고, 도착이 서버에 전해진다.
TEST(NetGame_PlayersReceiveTheWorld) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    CHECK(host.ClientSession() == nullptr && host.ServerReplication() != nullptr);
    const ObjectHandle early = SpawnReplicated(table);
    table.Step();
    CHECK(!host.ServerReplication()->Find(early).IsNull());

    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint32 link = LinkAt(table, 0);
    REQUIRE(link != 0);
    CHECK(host.ReplicationLinkOf(0) == 0 && host.ReplicationLinkOf(0xffffffff) == 0);
    REQUIRE(RunUntilSettled(table, link));
    CHECK(peer.frames > 0 && peer.messages == 0);

    // 이 사람의 것이다.
    const ObjectHandle owned = SpawnReplicated(table, ControllerAt(table, 0));
    table.Step();
    CHECK(OwnerOf(table, owned) == link && OwnerOf(table, early) == 0);
    CHECK(!host.ServerReplication()->IsSettled(link));
    REQUIRE(RunUntilSettled(table, link));

    // 한 패킷에 들지 않는 것은 메시지로 간다.
    World& world = *table.Current();
    Array<RootRef<Object>> items(table.allocator);
    for (uint32 index = 0; index < 250; ++index) {
        char name[] = "Item000";
        name[4] = static_cast<char>('0' + index / 100);
        name[5] = static_cast<char>('0' + index / 10 % 10);
        name[6] = static_cast<char>('0' + index % 10);
        auto item = world.Objects().NewObject<Object>(
            world.Access(), ObjectTypeIdOf<ReplicatedItem>(), early, name);
        REQUIRE(item);
        {
            // 0이면 작아서 한 패킷에 다 든다.
            auto borrow =
                world.Objects().Resolve<ReplicatedItem>(world.Access(), item.Value().Handle());
            REQUIRE(borrow);
            auto value = borrow.Value().Get();
            REQUIRE(value);
            value.Value()->count = 0x40000000 + static_cast<int32>(index);
        }

        REQUIRE(world.With<Actor>(early, [&](Actor& value) noexcept {
            return value.AddReplicatedSubobject(item.Value().Handle());
        }));
        REQUIRE(items.TryPushBack(Move(item.Value())));
    }

    const uint32 before = peer.frames;
    REQUIRE(RunUntilSettled(table, link));
    CHECK(peer.messages > 0 || peer.frames > before);
    PeerClient& late = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return late.started == 1; }));
    REQUIRE(RunUntilSettled(table, LinkAt(table, 1)));
    CHECK(late.messages > 0 && late.closed == 0 && peer.closed == 0);
    items.Clear();
}

// 패킷이 없어져도 다시 보내 끝난다. 없어진 것이 전해지지 않으면 멈춘 채로 남는다.
TEST(NetGame_LostPacketsAreSentAgain) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint32 link = LinkAt(table, 0);
    REQUIRE(RunUntilSettled(table, link));
    for (uint32 round = 0; round < 5; ++round) {
        peer.refusesFrames = true;
        (void)SpawnReplicated(table);
        table.Run(3);
        CHECK(!table.Host().ServerReplication()->IsSettled(link));
        peer.refusesFrames = false;
        REQUIRE(RunUntilSettled(table, link));
    }

    CHECK(peer.closed == 0 && peer.refused > 0);
}

// 나간 사람의 것은 아무의 것도 아니다. 다음 사람이 같은 번호를 받아도 그 사람의 것이 되지 않는다.
TEST(NetGame_LeavingPlayersLeaveNoOwnership) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& first = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return first.started == 1; }));
    const uint32 link = LinkAt(table, 0);
    const ObjectHandle owned = SpawnReplicated(table, ControllerAt(table, 0));
    table.Step();
    REQUIRE(OwnerOf(table, owned) == link);
    first.session.Disconnect();
    REQUIRE(table.RunUntil([&]() noexcept { return table.Host().PlayerCount() == 0; }));
    CHECK(table.state.logouts == 1 && table.state.replicatingLogouts == 1);
    CHECK(OwnerOf(table, owned) == 0);

    PeerClient& second = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return second.started == 1; }));
    CHECK(LinkAt(table, 0) == link && OwnerOf(table, owned) == 0);
    REQUIRE(RunUntilSettled(table, link));
}

// 들어오지 못한 사람은 복제 연결을 남기지 않는다.
TEST(NetGame_FailedLoginsLeaveNoReplicationLink) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    table.state.failLogin = true;
    PeerClient& failed = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return failed.closed == 1; }));
    table.state.failLogin = false;
    table.state.kickInPostLogin = true;
    PeerClient& kicked = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return kicked.closed == 1; }));
    CHECK(kicked.reason == NetCloseReason::Kicked);
    table.state.kickInPostLogin = false;
    PeerClient& peer = table.Join(2);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    // 번호는 빈 가장 작은 것이다.
    CHECK(LinkAt(table, 0) == 1);
}

// 그룹을 쓰는 Actor는 그 그룹에 든 사람에게만 간다. 게임은 NetHost로 바꾼다.
TEST(NetGame_GroupsChooseWhoReceives) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    PeerClient& first = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return first.started == 1; }));
    PeerClient& second = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return second.started == 1; }));
    NetServerReplication& replication = *host.ServerReplication();
    auto red = replication.AddGroup("Red");
    REQUIRE(red);
    const uint32 in = LinkAt(table, 0);
    const uint32 out = LinkAt(table, 1);
    REQUIRE(replication.SetGroupMember(red.Value(), in, true));

    const ObjectHandle flag = SpawnReplicated(table);
    REQUIRE(host.SetActorGroup(flag, red.Value()));
    table.Step();
    REQUIRE(RunUntilSettled(table, in));
    REQUIRE(RunUntilSettled(table, out));
    const auto reaches = [&](uint32 link) noexcept {
        return replication.RecordState(link, replication.Find(flag)) != NetRecordState::None;
    };
    CHECK(reaches(in) && !reaches(out));

    // 쓰는 것이 있는 동안에는 없앨 수 없다.
    auto busy = host.RemoveGroup(red.Value());
    CHECK((!busy && busy.Error() == ErrorCode::Busy));
    REQUIRE(host.SetActorGroup(flag, {}));
    REQUIRE(host.RemoveGroup(red.Value()));
    auto gone = host.RemoveGroup(red.Value());
    CHECK((!gone && gone.Error() == ErrorCode::InvalidArgument));
    auto unknown = host.SetActorGroup(flag, red.Value());
    CHECK((!unknown && unknown.Error() == ErrorCode::InvalidArgument));
    table.Step();
    REQUIRE(RunUntilSettled(table, out));
    CHECK(reaches(in) && reaches(out));

    REQUIRE(table.Current()->DestroyActor(flag));
    auto missing = host.SetActorGroup(flag, {});
    CHECK((!missing && missing.Error() == ErrorCode::NotFound));

    // 복제하는 World가 없다.
    REQUIRE(table.engine->DestroyWorld(table.Current(), EndPlayReason::Quit));
    auto early = host.SetActorGroup(flag, {});
    CHECK((!early && early.Error() == ErrorCode::NotReady));
    early = host.RemoveGroup(red.Value());
    CHECK((!early && early.Error() == ErrorCode::NotReady));
}

// World가 바뀌면 복제도 새것이다. 옛 World의 정리와 로그아웃은 복제하지 않는다.
TEST(NetGame_EachWorldReplicatesOnItsOwn) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    PeerClient& first = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return first.started == 1; }));
    uint32 connection = 0;
    table.WithNetPlayer(0, [&](NetPlayer& player) noexcept { connection = player.ConnectionId(); });
    const ObjectHandle old = SpawnReplicated(table, ControllerAt(table, 0));
    table.Step();
    REQUIRE(!host.ServerReplication()->Find(old).IsNull());

    REQUIRE(table.Open("Harbor"));
    CHECK(table.state.logouts == 1 && table.state.replicatingLogouts == 0);
    CHECK(host.ReplicationLinkOf(connection) == 0);
    REQUIRE(host.ServerReplication() != nullptr);
    CHECK(host.ServerReplication()->Find(old).IsNull());
    REQUIRE(table.RunUntil([&]() noexcept { return first.closed == 1; }));

    (void)SpawnReplicated(table);
    PeerClient& second = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return second.started == 1; }));
    REQUIRE(RunUntilSettled(table, LinkAt(table, 0)));
    CHECK(second.frames > 0);

    REQUIRE(table.engine->DestroyWorld(table.Current(), EndPlayReason::Quit));
    // OnWorldEnding 없이 끝난다. Actor는 복제가 살아 있는 채로 정리된다.
    CHECK(host.ServerReplication() == nullptr && host.PlayerCount() == 0);
    REQUIRE(table.RunUntil([&]() noexcept { return second.closed == 1; }));
}

// 로그인 어디에서 메모리가 없어도 들어오거나 나갈 뿐이고, 다음 사람은 온전히 들어온다.
TEST(NetGame_LoginsSurviveFailedAllocations) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    (void)SpawnReplicated(table);
    NetHost& host = table.Host();
    bool reached = true;
    uint32 failures = 0;
    uint32 refused = 0;
    for (uint64 attempt = 1; reached; ++attempt) {
        auto made = UniquePtr<PeerClient>::TryMake(system);
        REQUIRE(made);
        PeerClient& peer = *made.Value();
        table.extra = &peer;
        table.Connect(peer);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.accepted == 1; }, 10 * Second));
        // WorldReady가 가는 중이다. 다음 몇 frame 가운데 하나가 로그인시키고, 그 뒤의 하나가
        // 시작시킨다. frame마다 attempt번째 할당이 실패한다.
        reached = false;
        for (uint32 frame = 0; frame < 12; ++frame) {
            failing.FailOnAttempt(attempt);
            CHECK(table.engine->RunFrame().IsOk());
            reached = reached || failing.Attempts() >= attempt;
            failing.DisableFailure();
            table.StepPeers();
        }

        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1 || peer.closed == 1; },
                               10 * Second));
        failures += reached;
        refused += peer.closed;
        if (peer.closed == 0) {
            CHECK(host.PlayerCount() == 1 && LinkAt(table, 0) == 1);
            peer.session.Disconnect();
        }

        REQUIRE(table.RunUntil([&]() noexcept { return host.PlayerCount() == 0; }, 10 * Second));
        CHECK(!table.engine->IsExitRequested());
        table.extra = nullptr;
    }

    CHECK(failures > 5 && refused > 0);
    PeerClient& last = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return last.started == 1; }));
    CHECK(LinkAt(table, 0) == 1);
    REQUIRE(RunUntilSettled(table, 1));
}

// 로그인 hook이 만든 것은 첫 송신부터 그 사람에게만 가고, hook이 남을 내보내도 된다.
TEST(NetGame_LoginHooksCanSpawnAndRemoveOthers) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    static ObjectHandle hidden;
    hidden = {};
    PeerClient& first = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return first.started == 1; }));
    table.state.onPostLogin = [](World& world, ObjectHandle controller) noexcept {
        SpawnParams params;
        params.owner = controller;
        auto made = world.SpawnActor<ReplicatedActor>(params);
        REQUIRE(made);
        hidden = made.Value();
        auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<Actor>());
        PropertyPathBuffer path;
        REQUIRE(type && ParsePropertyPath(type.Value(), StringView("replication.filter"), path));
        FieldValue filter(NetAllocator());
        filter.kind = ValueKind::Enum;
        filter.type = TypeIdOf<NetFilterKind>();
        filter.signedInteger = static_cast<int64>(NetFilterKind::OwnerOnly);
        REQUIRE(PathWrite(world.Objects(), world.Access(), hidden, path.View(), filter));
        CHECK(world.With<Actor>(hidden,
                                [](Actor& value) noexcept { return value.SetReplicated(true); }));
    };
    PeerClient& second = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return second.started == 1; }));
    NetServerReplication& replication = *table.Host().ServerReplication();
    REQUIRE(RunUntilSettled(table, LinkAt(table, 1)));
    CHECK(OwnerOf(table, hidden) == LinkAt(table, 1));
    CHECK(replication.RecordState(LinkAt(table, 1), replication.Find(hidden)) !=
          NetRecordState::None);
    CHECK(replication.RecordState(LinkAt(table, 0), replication.Find(hidden)) ==
          NetRecordState::None);

    // 셋째가 들어오면서 첫째를 내보낸다.
    table.state.onPostLogin = [](World&, ObjectHandle) noexcept {
        CHECK(rules->client->WithInstance([](GameInstance& game) noexcept {
            NetHost& host = game.GetSubsystem<NetInstanceSubsystem>()->Host();
            uint32 connection = 0;
            CHECK(game.WithPlayer<NetPlayer>(host.PlayerAt(0), [&](NetPlayer& player) noexcept {
                connection = player.ConnectionId();
            }));
            return host.TryKick(connection, "Make room");
        }));
    };
    PeerClient& third = table.Join(2);
    REQUIRE(table.RunUntil([&]() noexcept { return third.started == 1; }));
    REQUIRE(table.RunUntil([&]() noexcept { return first.closed == 1; }));
    CHECK(first.reason == NetCloseReason::Kicked);
    // 서버는 닫힘이 확인된 뒤에 정리한다.
    REQUIRE(table.RunUntil([&]() noexcept { return table.Host().PlayerCount() == 2; }));
    CHECK(OwnerOf(table, hidden) == LinkAt(table, 0));
    REQUIRE(RunUntilSettled(table, LinkAt(table, 1)));
    CHECK(LinkAt(table, 0) != LinkAt(table, 1));
}

// 복제를 열 메모리가 없으면 그 World는 열리지 않는다. 다음에 연 World는 온전하다.
TEST(NetGame_WorldsThatCannotReplicateDoNotOpen) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    uint32 failures = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; attempt += 1 + attempt / 8) {
        failing.FailOnAttempt(attempt);
        const bool opened = table.Open("Harbor").IsOk();
        reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        failures += !opened;
        CHECK(opened == (host.ServerReplication() != nullptr));
        CHECK(!table.engine->IsExitRequested());
        REQUIRE(table.Open("Arena"));
        REQUIRE(host.ServerReplication() != nullptr);
    }

    CHECK(failures > 5);
    (void)SpawnReplicated(table);
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    REQUIRE(RunUntilSettled(table, LinkAt(table, 0)));
}

} // namespace rocks::net::test::net_game_replication_tests_file
