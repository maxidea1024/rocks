#include "NetRpcEventTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetTransport/NetPacketWriter.h>

// 없어지는 객체의 RPC가 다른 규칙과 겹치는 때다(Docs/Design/GameNetworking 8.15절). 규칙
// 하나하나는 NetRpcEventDestroyTests가 본다.
namespace rocks::net::test {
namespace net_rpc_event_ending_tests_file {

using namespace reflection_fixture;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

// 클라이언트의 객체 하나에서 돈 것이다. 객체가 없어진 뒤에도 남는다.
struct Ear {
    explicit Ear(Allocator& allocator) noexcept : heard(allocator) {
    }

    // 그 전에 돈 것도 옮긴다.
    void Listen(RpcEvents* events) noexcept {
        if (events == nullptr || events->hook != nullptr) {
            return;
        }

        CHECK(!listening); // 같은 객체를 두 번 만들지 않는다
        listening = true;
        CHECK(heard.TryAppend(events->log.View()));
        events->hook = [](RpcEvents&, int32 value, void* user) noexcept {
            CHECK(static_cast<Ear*>(user)->heard.TryPushBack(value));
        };
        events->hookUser = this;
    }

    // 0부터 빠짐없이 차례로 돌았는지다.
    bool IsOrdered() const noexcept {
        bool ordered = true;
        for (usize at = 0; at < heard.Size(); ++at) {
            ordered = ordered && heard[at] == static_cast<int32>(at);
        }

        return ordered;
    }

    Array<int32> heard;
    bool listening = false;
};

struct Life : Ear {
    using Ear::Ear;

    RootRef<RpcEvents> root;
    NetObjectId id{};
    int32 called = 0;
    bool known = false; // 끝낼 때 클라이언트가 갖고 있었다
    bool ended = false;
};

// 번호가 몇 개뿐인 서버가 객체를 끝없이 만들고 부르고 없앤다. 패킷과 확인을 잃고, 클라이언트의
// 시작 처리가 한동안 오지 않기도 한다. 갖고 있던 객체의 신뢰 RPC는 하나도 빠지지 않는다.
TEST(NetRpcEnding_RandomLivesHearEverything) {
    ReplicationTypes types;
    uint64 lost = 0;
    for (uint32 seed = 1; seed <= 16; ++seed) {
        const bool pauses = seed % 2 == 0;
        RandomStream random(seed * 7'919);
        RpcEventBed bed(types, {.server = {.maxObjects = 6}});
        ClientSide& client = bed.Client();
        Array<UniquePtr<Life>> lives(types.allocator);
        struct Flying {
            TestPacket packet;
            bool read = false;
        };
        Array<UniquePtr<Flying>> flying(types.allocator);
        uint64 cut = 0;
        const auto finish = [&](Life& life) noexcept {
            // 가장 흔한 모양이다. 마지막으로 부르고 바로 없앤다.
            bed.server.Get(life.root).SendTell(life.called++);
            CHECK(bed.last.drop == NetRpcDrop::None);
            life.known = life.listening;
            life.ended = true;
            const uint64 before = bed.SendDrops(NetRpcDrop::WithObject);
            if (random.NextUInt32Below(4) == 0) {
                bed.server.replication.StopReplication(life.id, bed.server.context);
            } else {
                bed.server.replication.Unregister(life.id);
            }

            // 앞의 순번 하나가 늦게 확정되는 동안 창보다 많이 불렀다.
            cut += life.known ? bed.SendDrops(NetRpcDrop::WithObject) - before : 0;
        };
        constexpr uint32 Rounds = 1'000;
        for (uint32 round = 0; round < Rounds + 200; ++round) {
            const bool busy = round < Rounds;
            if (busy && random.NextUInt32Below(4) == 0) {
                auto made = UniquePtr<Life>::TryMake(types.allocator, types.allocator);
                REQUIRE(made);
                Life& life = *made.Value();
                life.root = bed.server.Make<RpcEvents>();
                const auto id = bed.server.replication.Register({.root = life.root.Handle()},
                                                                bed.server.context);
                CHECK((id || id.Error() == ErrorCode::CapacityExceeded));
                if (id) {
                    life.id = id.Value();
                    REQUIRE(lives.TryPushBack(Move(made.Value())));
                }
            }

            for (const UniquePtr<Life>& life : lives) {
                // 하나의 파괴 레코드에 모두 들어갈 만큼만 쌓는다.
                const bool room =
                    bed.Rpcs().PendingCalls(bed.Connection()) + bed.Rpcs().HeldCalls() < 24;
                if (busy && !life->ended && room && random.NextUInt32Below(2) == 0) {
                    bed.server.Get(life->root).SendTell(life->called++);
                    CHECK(bed.last.drop == NetRpcDrop::None);
                }

                if (!life->ended && (!busy || random.NextUInt32Below(12) == 0)) {
                    finish(*life);
                }
            }

            if (pauses && random.NextUInt32Below(15) == 0) {
                client.host.playing = !client.host.playing;
            }

            client.host.playing = client.host.playing || !busy;
            bed.now += RpcEventBed::MsNs;
            bed.Pass();
            auto made = UniquePtr<Flying>::TryMake(types.allocator);
            REQUIRE(made);
            bed.Write(made.Value()->packet, 0, 300 + random.NextUInt32Below(200));
            const bool quiet = made.Value()->packet.bytes == 0;
            if (!quiet) {
                Flying& sent = *made.Value();
                if (!busy || random.NextUInt32Below(4) != 0) {
                    CHECK(bed.Read(sent.packet) == ErrorCode::None);
                    sent.read = true;
                    for (const UniquePtr<Life>& life : lives) {
                        life->Listen(client.Get<RpcEvents>(life->id));
                    }
                }

                CHECK(flying.TryPushBack(Move(made.Value())));
            }

            if (client.host.playing) {
                bed.Started();
            }

            for (bool wait = quiet || !busy; !flying.IsEmpty() && (wait || flying.Size() > 6);
                 wait = false) {
                const usize at = random.NextUInt32Below(static_cast<uint32>(flying.Size()));
                const bool known = flying[at]->read && (!busy || random.NextUInt32Below(5) != 0);
                bed.Resolve(flying[at]->packet, known);
                CHECK(flying.TryRemoveAt(at));
            }

            CHECK(bed.IsBalanced());
        }

        uint64 missing = 0;
        uint64 ran = 0;
        uint32 known = 0;
        for (const UniquePtr<Life>& life : lives) {
            CHECK(life->IsOrdered());
            ran += life->heard.Size();
            known += life->known ? 1 : 0;
            if (life->known) {
                missing += static_cast<usize>(life->called) - life->heard.Size();
            }
        }

        // 파괴 레코드에 넣지 못한 것과, 시작하지 못한 채 번호를 내준 객체의 것만 빠진다.
        CHECK((missing >= cut && (pauses || missing == cut)));
        CHECK((missing <= cut + bed.ReceiveDrops(NetRpcDrop::NotStarted) && cut * 20 < ran));
        CHECK(ran == bed.Got(StatRpcExecuted));
        CHECK((known > 40 && ran > 300));
        CHECK((client.replication.ObjectCount() == 0 && client.replication.WaitingRpcCount() == 0));
        CHECK(client.host.destroyed + client.host.detached == client.host.spawned);
        CHECK((flying.IsEmpty() && bed.Rpcs().PendingCalls(bed.Connection()) == 0));
        lost += missing - cut;
    }

    CHECK(lost > 0); // 번호가 급한 때도 지나갔다
}

// 레코드가 메시지로 가는 중에 없앤다. 메시지의 것과 남은 것이 차례로 한 번씩 돈다.
TEST(NetRpcEnding_AMessageMayBeOnItsWay) {
    ReplicationTypes types;
    for (const bool fresh : {true, false}) {
        RpcEventBed bed(types);
        auto root = bed.server.Make<ReplicatedInventory>();
        auto part = bed.server.Make<RpcEvents>();
        const NetObjectId id = bed.Register(root.Handle(), {});
        CHECK(bed.server.replication.AddSubobject(id, part.Handle(), bed.server.context));
        Ear ear(types.allocator);
        if (!fresh) {
            (void)bed.Sync();
            ear.Listen(bed.Client().Get<RpcEvents>(id, 1));
        }

        for (int32 value = 0; value < 500; ++value) {
            REQUIRE(bed.server.Get(root).order.TryPushBack(value));
        }

        bed.server.Mark(root.Handle(), "order");
        bed.Pass();
        bed.server.Get(part).SendTell(0);
        TestPacket packet;
        bed.Write(packet, 0, FullPacket);
        CHECK(packet.bytes == 0);
        TestMessages messages(types.allocator);
        CHECK(bed.server.replication.SendLargeRecords(bed.Connection(), messages,
                                                      bed.server.context) == 1);
        bed.server.Get(part).SendTell(1);
        CHECK(bed.last.drop == NetRpcDrop::None);
        bed.server.replication.Unregister(id);
        // 메시지는 패킷과 순서가 없다. 먼저 간 파괴를 늦은 메시지가 되살리면 안 되므로 기다린다.
        bed.Pass();
        bed.Write(packet, 0, FullPacket);
        CHECK((packet.bytes == 0 && bed.Rpcs().PendingCalls(bed.Connection()) == 2));
        CHECK(messages.DeliverNext(bed.server, bed.Client(), bed.Connection()));
        ear.Listen(bed.Client().Get<RpcEvents>(id, 1));
        CHECK((ear.listening && ear.heard.Size() == 1));
        (void)bed.Sync(FullPacket);
        CHECK((ear.IsOrdered() && ear.heard.Size() == 2));
        CHECK((bed.Client().host.destroyed == 1 && bed.Client().replication.ObjectCount() == 0));
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
    }
}

// 먼저 실리는 다른 객체가 있어 큰 객체의 레코드가 빈 패킷을 만나지 못한다. 그래도 필드에 밀린
// RPC는 언젠가 메시지로 간다.
TEST(NetRpcEnding_OtherRecordsDoNotHideACrowdedCall) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    auto busy = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.Register({.root = busy.Handle(), .required = NetRequired::All},
                                          bed.server.context));
    auto root = bed.server.Make<ReplicatedInventory>();
    auto part = bed.server.Make<RpcEvents>();
    const NetObjectId id = bed.Register(root.Handle(), {});
    CHECK(bed.server.replication.AddSubobject(id, part.Handle(), bed.server.context));
    (void)bed.Sync(FullPacket);
    Ear ear(types.allocator);
    ear.Listen(bed.Client().Get<RpcEvents>(id, 1));
    REQUIRE(ear.listening);
    Array<uint8> load(types.allocator);
    REQUIRE(load.TryResize(900));
    TestMessages messages(types.allocator);
    for (int32 round = 0; round < 5; ++round) {
        bed.server.Get(part).SendLoad(load);
        CHECK(bed.last.drop == NetRpcDrop::None);
        const usize before = ear.heard.Size();
        uint32 passes = 0;
        for (; passes < 30 && ear.heard.Size() == before; ++passes) {
            bed.server.Get(busy).SendTell(0);
            auto& order = bed.server.Get(root).order;
            order.Clear();
            for (int32 value = 0; value < 150; ++value) {
                REQUIRE(order.TryPushBack((value + round + static_cast<int32>(passes)) % 1'000));
            }

            bed.server.Mark(root.Handle(), "order");
            bed.Pass();
            // 패스마다 한 패킷이다.
            TestPacket packet;
            bed.Write(packet, 0, FullPacket);
            REQUIRE(packet.bytes != 0);
            CHECK(bed.Read(packet) == ErrorCode::None);
            bed.Resolve(packet, true);
            (void)bed.server.replication.SendLargeRecords(bed.Connection(), messages,
                                                          bed.server.context);
            while (messages.DeliverNext(bed.server, bed.Client(), bed.Connection())) {
            }
        }

        CHECK((ear.heard.Size() == before + 1 && passes > 2 && passes <= 10));
    }

    CHECK(logs.errors == 0);
}

} // namespace net_rpc_event_ending_tests_file
} // namespace rocks::net::test
