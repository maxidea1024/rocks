#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetRpcOutbox.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 레벨에 놓인 Actor의 RPC다(Docs/Design/GameNetworking 6.54·6.55·8.15절).
namespace rocks::net::test::net_world_rpc_tests_file {

using world_fixture::RpcActor;

namespace {

NetRpcDrop SubmitFrom(ServerWorld& server, ObjectHandle speaker, StringView rpc,
                      Span<const void* const> arguments) noexcept {
    const NetServerReplication& replication = server.Server();
    const NetObjectPart* part = replication.PartOf({.object = replication.Find(speaker)});
    const Span<const NetRpcSchema> rpcs =
        part != nullptr ? replication.Table().At(part->schema)->Rpcs() : Span<const NetRpcSchema>();
    uint32 number = 0;
    while (number < rpcs.Size() && rpcs[number].FullName() != rpc) {
        ++number;
    }

    CHECK(number < rpcs.Size());
    if (number == rpcs.Size()) {
        return NetRpcDrop::NotRegistered;
    }

    return server.Server().Rpcs().Submit(speaker, number, arguments, 0).drop;
}

NetRpcDrop ShoutFrom(ServerWorld& server, ObjectHandle speaker, int32 amount) noexcept {
    const void* const arguments[] = {&amount};
    return SubmitFrom(server, speaker, "RpcActor::Shout", arguments);
}

// 레벨에 RpcActor가 하나 더 놓여 있다.
struct RpcLevelLink : LevelLink {
    RpcLevelLink() noexcept : LevelLink(&AddActor), logs(server.allocator) {
    }

    static void AddActor(World& author, SavedLevel& saved, ObjectHandle level) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = author.SpawnActor<RpcActor>(params);
        REQUIRE(actor);
        CHECK(author.With<Actor>(actor.Value(),
                                 [](Actor& value) noexcept { return value.SetReplicated(true); }));
        saved.extra = author.GetEntityId(actor.Value());
    }

    ObjectHandle SpeakerThere() noexcept {
        return Server().FindActorByEntityId(saved.extra);
    }

    ObjectHandle SpeakerHere() noexcept {
        return Client().FindActorByEntityId(saved.extra);
    }

    NetRpcDrop Shout(int32 amount) noexcept {
        return ShoutFrom(server, SpeakerThere(), amount);
    }

    // 패킷에 들어가지 않는 것이다.
    NetRpcDrop Spread(int32 amount) noexcept {
        Array<uint8> bytes(server.allocator);
        CHECK(bytes.TryResize(12'000));
        for (usize at = 0; at < bytes.Size(); ++at) {
            bytes[at] = RpcActor::ByteOf(amount, at);
        }

        const void* const arguments[] = {&amount, &bytes};
        return Submit("RpcActor::Spread", arguments);
    }

    NetRpcDrop Submit(StringView rpc, Span<const void* const> arguments) noexcept {
        return SubmitFrom(server, SpeakerThere(), rpc, arguments);
    }

    // 이쪽에서 돈 수다. 없으면 0이다.
    uint32 Heard() noexcept {
        uint32 heard = 0;
        (void)Client().With<RpcActor>(SpeakerHere(),
                                      [&](RpcActor& value) noexcept { heard = value.shouts; });
        return heard;
    }

    NetTouch Touch() noexcept {
        return server.Server().TouchOf(server.Find(SpeakerThere()));
    }

    GameLogCounter logs;
};

} // namespace

// 저장된 그대로라 보내지 않던 Actor다. 부르면 손댄 것이 되고 회차부터 받는다.
TEST(NetWorldRpc_UntouchedActorsHear) {
    RpcLevelLink link;
    link.OpenBoth();
    link.Settle();
    CHECK((link.Touch() == NetTouch::None && !link.SpeakerHere().IsNull()));
    CHECK(link.Shout(1) == NetRpcDrop::None);
    CHECK(link.Shout(2) == NetRpcDrop::None);
    CHECK(link.Touch() == NetTouch::Rpc);
    link.Settle();
    CHECK((link.Heard() == 2 && link.server.Server().IsSettled(link.connection)));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
    CHECK(IsQuiet(link.logs));
}

// 처음 부른 것이 크다. 번호와 회차가 먼저 가고 메시지는 그 뒤에 간다.
TEST(NetWorldRpc_TheFirstCallMayBeLarge) {
    RpcLevelLink link;
    link.OpenBoth();
    link.Settle();
    CHECK((link.Touch() == NetTouch::None && !link.SpeakerHere().IsNull()));
    CHECK((link.Spread(3) == NetRpcDrop::None && link.Shout(4) == NetRpcDrop::None));
    CHECK(link.Touch() == NetTouch::Rpc);
    for (uint32 pass = 0;
         pass < 10 && link.server.Server().Rpcs().PendingCalls(link.connection) != 0; ++pass) {
        link.Settle();
    }

    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
    CHECK(link.Client().With<RpcActor>(link.SpeakerHere(), [](RpcActor& value) noexcept {
        CHECK((value.spreads == 1 && value.shouts == 1 && value.wrongBytes == 0));
        CHECK(value.lastAmount == 4);
    }));
    CHECK(IsQuiet(link.logs));
}

// 서버가 레벨을 올렸고 이쪽은 아직이다. 받을 수 없는 연결에는 쌓아 두지 않는다.
TEST(NetWorldRpc_CallsBeforeTheLevelHaveNoListener) {
    RpcLevelLink link;
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    CHECK(link.Shout(1) == NetRpcDrop::NoRecipient);
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    CHECK(link.Heard() == 0);
    CHECK(link.Shout(2) == NetRpcDrop::None);
    link.Settle();
    CHECK((link.Heard() == 1 && IsQuiet(link.logs)));
}

// 번호를 보냈지만 도착했는지 아직 모른다. 부른 것은 그 뒤에 돈다.
TEST(NetWorldRpc_CallsWaitForTheNumber) {
    RpcLevelLink link;
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    REQUIRE(!link.OpenClient().IsNull());
    {
        DirectReports reports(link.server, link.connection);
        link.client.receiver->SendLevelReports(reports, true);
    }

    link.server.Send();
    DirectMessages messages(link.client, link.server.allocator);
    link.server.replication->SendMessages(link.connection, messages);
    REQUIRE(!messages.delivered.IsEmpty());
    const NetObjectId id = link.server.Find(link.SpeakerThere());
    CHECK(link.server.Server().RpcPeerOf(link.connection, id).state == NetRecordState::Binding);
    CHECK((link.Shout(1) == NetRpcDrop::None && link.Shout(2) == NetRpcDrop::None));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 2);
    for (const uint32 sequence : messages.delivered) {
        link.server.Server().OnMessageDelivered(link.connection, sequence);
    }

    link.Settle();
    CHECK((link.Heard() == 2 && IsQuiet(link.logs)));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
}

// 번호를 보내는 사이에 없앤 Actor다. 클라이언트의 레벨에 있던 그 Actor가 듣고 없어진다.
TEST(NetWorldRpc_ActorsMayEndBeforeTheNumberArrives) {
    RpcLevelLink link;
    struct Heard {
        Heard() noexcept {
            world_fixture::SetRpcHook(
                [](Object&, void* user) noexcept { ++static_cast<Heard*>(user)->calls; }, this);
        }

        ~Heard() {
            world_fixture::SetRpcHook(nullptr, nullptr);
        }

        uint32 calls = 0;
    } heard;
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    REQUIRE(!link.OpenClient().IsNull());
    {
        DirectReports reports(link.server, link.connection);
        link.client.receiver->SendLevelReports(reports, true);
    }

    link.server.Send();
    DirectMessages messages(link.client, link.server.allocator);
    link.server.replication->SendMessages(link.connection, messages);
    const NetObjectId id = link.server.Find(link.SpeakerThere());
    REQUIRE(link.server.Server().RpcPeerOf(link.connection, id).state == NetRecordState::Binding);
    CHECK(link.Shout(1) == NetRpcDrop::None);
    CHECK(link.Shout(2) == NetRpcDrop::None);
    CHECK(link.Server().DestroyActor(link.SpeakerThere()));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 2);
    for (const uint32 sequence : messages.delivered) {
        link.server.Server().OnMessageDelivered(link.connection, sequence);
    }

    link.Settle();
    CHECK((heard.calls == 2 && link.SpeakerHere().IsNull()));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
    CHECK((link.error == ErrorCode::None && IsQuiet(link.logs)));
}

// 이쪽이 레벨을 내린 것을 서버가 아직 모른다. 온 것은 버리고, 다시 올리면 새 회차로 듣는다.
TEST(NetWorldRpc_CallsForAnUnloadedLevelAreDropped) {
    RpcLevelLink link;
    link.OpenBoth();
    link.Settle();
    CHECK(link.Shout(1) == NetRpcDrop::None);
    link.Settle();
    REQUIRE(link.Heard() == 1);

    CHECK(link.Shout(2) == NetRpcDrop::None);
    HeldPacket flying;
    link.server.Frame();
    link.Hold(flying);
    CHECK(link.Shout(3) == NetRpcDrop::None);
    REQUIRE(link.Client().DestroyLevel(link.clientLevel));
    link.client.Frame();
    CHECK(link.Resolve(flying, true));
    link.Settle();
    CHECK((link.SpeakerHere().IsNull() && link.error == ErrorCode::None));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);

    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    CHECK(link.Heard() == 0);
    CHECK(link.Shout(4) == NetRpcDrop::None);
    link.Settle();
    CHECK((link.Heard() == 1 && IsQuiet(link.logs)));
}

// 레벨의 Actor를 끊었다가 다시 복제하면 같은 객체가 새 번호를 받는다. 앞 번호로 온 것이 다 돌면
// 그때의 부분만 놓고 새 번호의 부분은 남는다.
TEST(NetWorldRpc_NewPartsOutliveTheOldCalls) {
    WorldLink link(false); // 시작하지 않은 World에서는 받은 것이 기다린다
    GameLogCounter logs(link.server.allocator);
    SavedLevel saved(link.server.allocator, link.server.types, &RpcLevelLink::AddActor, nullptr);
    World& there = *link.server.world;
    World& world = *link.client.world;
    REQUIRE(!saved.Open(there, link.server.types).IsNull());
    REQUIRE(!saved.Open(world, link.client.types).IsNull());
    const ObjectHandle speaker = there.FindActorByEntityId(saved.extra);
    const ObjectHandle here = world.FindActorByEntityId(saved.extra);
    REQUIRE((!speaker.IsNull() && !here.IsNull()));
    const auto step = [&](uint32 count) noexcept {
        for (uint32 at = 0; at < count; ++at) {
            REQUIRE(link.Step());
        }
    };
    const auto add = [&](StringView name) noexcept -> RootRef<Object> {
        auto made = there.Objects().NewObject<Object>(
            there.Access(), ObjectTypeIdOf<world_fixture::RpcItem>(), speaker, name);
        CHECK((made && link.server.AddItem(speaker, made.Value().Handle())));
        return made ? Move(made.Value()) : RootRef<Object>();
    };
    // 이 번호의 소유 객체다. 없으면 null이다.
    const auto itemOf = [&](NetObjectId id) noexcept {
        ObjectHandle item;
        for (uint32 part = 1; part < link.client.receiver->Replication().PartCount(id); ++part) {
            const ObjectHandle found = link.client.FindPart(id, part);
            item = world.With<world_fixture::RpcItem>(found, [](auto&) noexcept {}) ? found : item;
        }

        return item;
    };
    struct Heard {
        uint32 calls = 0;
        int32 amounts[4] = {};
    } heard;
    world_fixture::SetRpcHook(
        [](Object& object, void* user) noexcept {
            auto& self = *static_cast<Heard*>(user);
            self.amounts[self.calls++ % 4] = static_cast<RpcActor&>(object).lastAmount;
        },
        &heard);
    const RootRef<Object> before = add("Lamp");
    step(3);
    const NetObjectId first = link.server.Find(speaker);
    const ObjectHandle old = itemOf(first);
    REQUIRE((!old.IsNull() && world.HoldsNetObject(here, old)));
    CHECK(ShoutFrom(link.server, speaker, 1) == NetRpcDrop::None);
    step(1);
    REQUIRE(link.server.Stop(speaker, true));
    step(2);
    CHECK((heard.calls == 0 && world.HoldsNetObject(here, old)));

    REQUIRE(link.server.RemoveItem(speaker, before.Handle()));
    REQUIRE(link.server.SetReplicated(speaker, true));
    const RootRef<Object> after = add("Bulb");
    step(4);
    const NetObjectId second = link.server.Find(speaker);
    CHECK((!second.IsNull() && link.client.Find(second) == here));
    const ObjectHandle kept = itemOf(second);
    CHECK((!kept.IsNull() && !(kept == old) && world.HoldsNetObject(here, old)));
    CHECK(ShoutFrom(link.server, speaker, 2) == NetRpcDrop::None);
    step(2);
    CHECK(heard.calls == 0);
    REQUIRE(world.BeginPlay());
    step(2);
    link.client.receiver->RunRpcs(nullptr);
    step(1);
    world_fixture::SetRpcHook(nullptr, nullptr);
    CHECK((heard.calls == 2 && heard.amounts[0] == 1 && heard.amounts[1] == 2));
    CHECK((world.HoldsNetObject(here, kept) && !world.HoldsNetObject(here, old)));
    CHECK((itemOf(second) == kept && link.client.IsLive(here)));
    CHECK(link.client.receiver->Replication().WaitingRpcCount() == 0);
    CHECK((link.error == ErrorCode::None && IsQuiet(logs)));
}

// 끊었다가 다시 복제한 레벨의 Actor를 바로 없앤다. 새 번호는 제어 메시지로 간다. 그 도착을 서버가
// 알기 앞이든 뒤든, 이쪽이 적용하기 앞이든 뒤든 이쪽의 Actor도 없어지고 마지막 말이 돈다.
TEST(NetWorldRpc_RestartedActorsMayEndAtOnce) {
    uint32 heard = 0;
    world_fixture::SetRpcHook([](Object&, void* user) noexcept { ++*static_cast<uint32*>(user); },
                              &heard);
    for (uint32 round = 0; round < 8; ++round) {
        const bool confirms = (round & 1) != 0;
        const bool calls = (round & 2) != 0;
        const bool settles = (round & 4) != 0;
        RpcLevelLink link;
        link.OpenBoth();
        link.Settle();
        CHECK(link.Shout(1) == NetRpcDrop::None);
        link.Settle();
        const ObjectHandle here = link.SpeakerHere();
        const ObjectHandle speaker = link.SpeakerThere();
        REQUIRE((!here.IsNull() && heard == 1));
        REQUIRE(link.server.Stop(speaker, true));
        link.Settle();
        CHECK((link.server.Find(speaker).IsNull() && link.client.IsLive(here)));

        REQUIRE(link.server.SetReplicated(speaker, true));
        link.server.Frame();
        link.server.Send();
        DirectMessages messages(link.client, link.server.allocator);
        link.server.replication->SendMessages(link.connection, messages);
        REQUIRE(!messages.delivered.IsEmpty());
        const auto confirm = [&]() noexcept {
            for (const uint32 sequence : messages.delivered) {
                link.server.Server().OnMessageDelivered(link.connection, sequence);
            }
        };
        if (settles) {
            link.client.receiver->Settle(nullptr, link.client.nowNs);
        }

        if (confirms) {
            confirm();
        }

        if (calls) {
            CHECK(link.Shout(2) == NetRpcDrop::None);
        }

        REQUIRE(link.Server().DestroyActor(speaker));
        if (!confirms) {
            confirm();
        }

        link.Settle();
        CHECK((link.SpeakerHere().IsNull() && !link.client.IsLive(here)));
        CHECK(heard == (calls ? 2 : 1));
        CHECK(link.client.receiver->Replication().WaitingRpcCount() == 0);
        CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
        CHECK((link.error == ErrorCode::None && IsQuiet(link.logs)));
        heard = 0;
    }

    world_fixture::SetRpcHook(nullptr, nullptr);
}

// 본문이 자기 레벨을 내린다. 뒤에 남은 것은 갈 곳이 없다. 떼어 낸 Actor와 없어질 Actor도 같다.
TEST(NetWorldRpc_BodiesMayUnloadTheLevel) {
    enum class Then : uint8 {
        Stays,
        Stops, // 복제를 끊고 이쪽에 남긴다
        Ends
    };
    for (const Then then : {Then::Stays, Then::Stops, Then::Ends}) {
        RpcLevelLink link;
        link.OpenBoth();
        link.Settle();
        struct State {
            RpcLevelLink& link;
            uint32 calls = 0;
        } state{.link = link};
        world_fixture::SetRpcHook(
            [](Object&, void* user) noexcept {
                auto& self = *static_cast<State*>(user);
                ++self.calls;
                CHECK(self.link.Client().DestroyLevel(self.link.clientLevel));
            },
            &state);
        CHECK((link.Shout(1) == NetRpcDrop::None && link.Shout(2) == NetRpcDrop::None));
        if (then == Then::Stops) {
            REQUIRE(link.server.Stop(link.SpeakerThere(), true));
        } else if (then == Then::Ends) {
            REQUIRE(link.Server().DestroyActor(link.SpeakerThere()));
        }

        link.Settle(6);
        world_fixture::SetRpcHook(nullptr, nullptr);
        CHECK((state.calls == 1 && link.SpeakerHere().IsNull()));
        CHECK(link.client.receiver->Replication().WaitingRpcCount() == 0);
        CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
        CHECK((link.error == ErrorCode::None && IsQuiet(link.logs)));

        // 다시 올리면 서버의 지금과 같다.
        REQUIRE(!link.OpenClient().IsNull());
        link.Settle(6);
        CHECK(link.SpeakerHere().IsNull() == (then == Then::Ends));
        CHECK((link.IsJoined(LevelPlain) && link.Follows(LevelPlain)));
        if (then == Then::Stays) {
            CHECK(link.Shout(3) == NetRpcDrop::None);
            link.Settle();
            CHECK(link.Heard() == 1);
        }

        CHECK((link.error == ErrorCode::None && IsQuiet(link.logs)));
    }
}

// 큰 RPC가 자리를 기다리는 동안에는 큰 상태가 그 자리를 채우지 않는다.
TEST(NetWorldRpc_LargeStateLeavesRoomForCalls) {
    // 보낸 것의 종류만 적는다.
    struct Kinds final : NetMessageSender {
        Result<uint32> TrySendMessage(Span<const uint8> message,
                                      const NetMessageOptions&) noexcept override {
            CHECK(count < 4);
            kinds[count++ % 4] = message[0];
            return Result<uint32>::Success(count);
        }

        NetMessageRoom MessageRoom() const noexcept override {
            return {.now = now, .largest = NetMaxReliableMessageBytes};
        }

        usize now = 0;
        uint8 kinds[4] = {};
        uint32 count = 0;
    };
    for (const bool calls : {false, true}) {
        RpcLevelLink link;
        link.OpenBoth();
        link.Settle();
        CHECK(link.Shout(1) == NetRpcDrop::None); // 번호를 받게 한다
        link.Settle();
        const ObjectHandle actor =
            link.server.Spawn(ObjectTypeIdOf<world_fixture::ReplicatedActor>(), true);
        Array<RootRef<Object>> items(link.server.allocator);
        for (uint32 at = 0; at < 200; ++at) {
            RootRef<Object> item = link.server.Item(actor);
            auto borrow = link.Server().Objects().Resolve<world_fixture::ReplicatedItem>(
                link.Server().Access(), item.Handle());
            REQUIRE(borrow);
            borrow.Value().Get().Value()->count = 0x40000000 + static_cast<int32>(at);
            REQUIRE(link.server.AddItem(actor, item.Handle()));
            REQUIRE(items.TryPushBack(Move(item)));
        }

        if (calls) {
            CHECK(link.Spread(7) == NetRpcDrop::None); // 12,000 byte다
        }

        link.server.Frame();
        link.server.Send();
        HeldPacket packet;
        (void)link.server.replication->WriteState(link.connection, packet.writer);
        CHECK(link.Resolve(packet, true));
        Kinds sender;
        sender.now = 8'000;
        link.server.replication->SendMessages(link.connection, sender);
        CHECK((calls ? sender.count == 0
                     : sender.count == 1 && sender.kinds[0] == NetLargeRecordMessageKind));
        if (calls) {
            sender.now = NetMaxReliableMessageBytes;
            link.server.replication->SendMessages(link.connection, sender);
            CHECK((sender.count == 2 && sender.kinds[0] == NetRpcMessageKind &&
                   sender.kinds[1] == NetLargeRecordMessageKind));
        }

        items.Clear();
        // 상태가 한 패킷을 넘는다는 경고 하나뿐이다.
        CHECK((link.logs.replicationWarnings == 1 && link.logs.replicationErrors == 0));
        CHECK((link.logs.warnings == 0 && link.logs.errors == 0));
    }
}

} // namespace rocks::net::test::net_world_rpc_tests_file
