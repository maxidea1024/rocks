#include "NetRpcEventTestSupport.h"

#include "../Private/NetRpcWire.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/NetMemory.h>

// RPC가 필드와 자리를 다투는 때와, 흐름이 끊기고 이어지는 때다(Docs/Design/GameNetworking 8.15절).
// 정상 연결의 신뢰 RPC는 언제나 언젠가 간다.
namespace rocks::net::test {
namespace net_rpc_event_space_tests_file {

using namespace reflection_fixture;

// 3은 frame의 머리다.
constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    for (usize at = 0; at < count; ++at) {
        bytes[at] = static_cast<uint8>(at * 7 + 1);
    }

    return bytes;
}

// 필드가 큰 루트에 RPC를 부르는 부분이 달렸다.
struct BigObject {
    BigObject(RpcEventBed& bed, int32 count) noexcept
        : root(bed.server.Make<ReplicatedInventory>()), part(bed.server.Make<RpcEvents>()) {
        id = bed.Register(root.Handle(), {});
        CHECK(bed.server.replication.AddSubobject(id, part.Handle(), bed.server.context));
        for (int32 value = 0; value < count; ++value) {
            REQUIRE(bed.server.Get(root).order.TryPushBack(value));
        }

        bed.server.Mark(root.Handle(), "order");
        (void)bed.Sync(FullPacket);
    }

    // 원소를 모두 바꾼다.
    void Change(RpcEventBed& bed) noexcept {
        auto& order = bed.server.Get(root).order;
        const auto count = static_cast<int32>(order.Size());
        order.Clear();
        ++changes;
        for (int32 value = 0; value < count; ++value) {
            REQUIRE(order.TryPushBack((value + changes) % 1000));
        }

        bed.server.Mark(root.Handle(), "order");
    }

    void Tell(RpcEventBed& bed, int32 value) noexcept {
        bed.server.Get(part).SendTell(value);
        CHECK(bed.last.drop == NetRpcDrop::None);
    }

    // 이 클라이언트에서 돈 것이 0부터 차례로 count개인지다.
    bool Heard(RpcEventBed& bed, usize count) noexcept {
        const RpcEvents* mine = bed.Client().Get<RpcEvents>(id, 1);
        bool same = mine != nullptr && mine->log.Size() == count;
        for (usize at = 0; same && at < count; ++at) {
            same = mine->log[at] == static_cast<int32>(at);
        }

        return same;
    }

    RootRef<ReplicatedInventory> root;
    RootRef<RpcEvents> part;
    NetObjectId id{};
    int32 changes = 0;
};

// 왕복마다 한 패킷 넘게 바뀌는 객체다. 언제나 메시지로 가고 RPC도 함께 간다.
TEST(NetRpcSpace_ObjectsThatNeverFitStillCall) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    BigObject object(bed, 900);
    TestMessages messages(types.allocator);
    int32 called = 0;
    for (uint32 round = 0; round < 30; ++round) {
        object.Change(bed);
        for (uint32 burst = 0; burst < 20; ++burst) {
            object.Tell(bed, called++);
        }

        bed.Pass();
        TestPacket packet;
        bed.Write(packet, 0, FullPacket);
        CHECK(packet.bytes == 0);
        (void)bed.server.replication.SendLargeRecords(bed.Connection(), messages,
                                                      bed.server.context);
        CHECK(messages.Count() == 1);
        // 가는 동안에도 바뀐다.
        object.Change(bed);
        bed.Pass();
        bed.Write(packet, 0, FullPacket);
        CHECK(packet.bytes == 0);
        CHECK(messages.DeliverNext(bed.server, bed.Client(), bed.Connection()));
        CHECK(bed.IsBalanced());
    }

    CHECK(object.Heard(bed, static_cast<usize>(called)));
    CHECK((bed.Rpcs().PendingCalls(bed.Connection()) == 0 && bed.Sent(StatRpcResent) == 0));
    CHECK((bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None));
    CHECK(logs.errors == 0);
}

// 패스마다 한 패킷만 나가고 필드가 그 패킷을 거의 다 쓴다. 두 번 밀리면 메시지로 함께 간다.
TEST(NetRpcSpace_FieldsDoNotHoldACallForever) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    BigObject object(bed, 200);
    TestMessages messages(types.allocator);
    for (int32 round = 0; round < 10; ++round) {
        bed.server.Get(object.part).SendLoad(BytesOf(types.allocator, 900));
        CHECK(bed.last.drop == NetRpcDrop::None);
        uint32 passes = 0;
        for (; passes < 10 && bed.Rpcs().PendingCalls(bed.Connection()) != 0; ++passes) {
            object.Change(bed);
            bed.Pass();
            TestPacket packet;
            bed.Write(packet, 0, FullPacket);
            CHECK((packet.bytes != 0) == (passes == 0));
            if (packet.bytes != 0) {
                CHECK(bed.Read(packet) == ErrorCode::None);
                bed.Resolve(packet, true);
            }

            (void)bed.server.replication.SendLargeRecords(bed.Connection(), messages,
                                                          bed.server.context);
            while (messages.DeliverNext(bed.server, bed.Client(), bed.Connection())) {
            }
        }

        CHECK(passes == 2);
        const RpcEvents* mine = bed.Client().Get<RpcEvents>(object.id, 1);
        REQUIRE(mine != nullptr);
        CHECK((mine->log.Size() == static_cast<usize>(round + 1) && !mine->failed));
    }

    // 자리가 있으면 다음 패킷에 RPC만 간다.
    object.Change(bed);
    bed.server.Get(object.part).SendLoad(BytesOf(types.allocator, 900));
    bed.Pass();
    CHECK(Deliver(bed.server, bed.Client(), bed.Connection(), FullPacket) == 2);
    CHECK((bed.Rpcs().PendingCalls(bed.Connection()) == 0 && logs.errors == 0));
}

// 메시지의 상한에 닿은 레코드다. RPC가 레코드를 상한 밖으로 밀어내지 않는다.
TEST(NetRpcSpace_CallsDoNotBlockALargeRecord) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    BigObject object(bed, 900);
    // 레코드의 크기를 잰다.
    object.Change(bed);
    bed.Pass();
    TestPacket packet;
    bed.Write(packet, 0, FullPacket);
    TestMessages messages(types.allocator);
    (void)bed.server.replication.SendLargeRecords(bed.Connection(), messages, bed.server.context);
    REQUIRE(messages.Count() == 1);
    const usize alone = messages.Front().Size();
    CHECK(messages.DeliverNext(bed.server, bed.Client(), bed.Connection()));

    messages.room.largest = alone + 40;
    for (int32 value = 0; value < 30; ++value) {
        object.Tell(bed, value);
    }

    for (uint32 round = 0; round < 20 && !object.Heard(bed, 30); ++round) {
        object.Change(bed);
        bed.Pass();
        bed.Write(packet, 0, FullPacket);
        CHECK(packet.bytes == 0);
        (void)bed.server.replication.SendLargeRecords(bed.Connection(), messages,
                                                      bed.server.context);
        REQUIRE(messages.Count() == 1);
        CHECK(messages.Front().Size() <= messages.room.largest);
        CHECK(messages.DeliverNext(bed.server, bed.Client(), bed.Connection()));
    }

    CHECK((object.Heard(bed, 30) && logs.errors == 0));
    CHECK(bed.SendDrops(NetRpcDrop::ObjectTooLarge) == 0);
}

// 부분이 많은 객체의 합은 크다. 그래도 가장 큰 RPC가 어느 부분에서든 간다.
TEST(NetRpcSpace_SumsLeaveRoomForTheLargestCall) {
    ReplicationTypes types;
    RpcEventBed bed(
        types, {.settings = {.maxLargeBytes = 0},
                .server = {.maxObjects = 1'048'576, .recordGuards = true, .checksumInterval = 1},
                .client = {.recordGuards = true, .checksum = true}});
    const auto object = bed.Add({.sync = false});
    constexpr usize Added = 40;
    Array<RootRef<RpcEvents>> parts(types.allocator);
    for (usize at = 0; at < Added; ++at) {
        CHECK(parts.TryPushBack(bed.server.Make<RpcEvents>()));
        CHECK(
            bed.server.replication.AddSubobject(object.id, parts[at].Handle(), bed.server.context));
    }

    (void)bed.Sync(FullPacket);
    const auto largest = [&](RpcEvents& events) noexcept {
        for (usize count = 1200; count != 0; --count) {
            events.SendLoad(BytesOf(types.allocator, count));
            if (bed.last.drop == NetRpcDrop::None) {
                return count;
            }
        }

        return usize{0};
    };
    const usize atRoot = largest(bed.Server(object));
    const usize atPart = largest(bed.server.Get(parts[Added - 1]));
    CHECK((atRoot > 1000 && atPart > 1000));
    bed.Drain(0, FullPacket);
    CHECK(bed.HeardCount(object) == 1);
    const RpcEvents* last = bed.Client().Get<RpcEvents>(object.id, Added);
    REQUIRE(last != nullptr);
    CHECK((last->blob.Size() == atPart && !last->failed));
}

// 먼저 보내는 객체에 RPC가 남아도 그 패킷의 자리는 다른 객체가 쓴다.
TEST(NetRpcSpace_RequiredObjectsLeaveTheRest) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    auto busy = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.Register({.root = busy.Handle(), .required = NetRequired::All},
                                          bed.server.context));
    const auto quiet = bed.Add();
    int32 heard = 0;
    for (int32 round = 0; round < 20; ++round) {
        for (uint32 burst = 0; burst < 6; ++burst) {
            bed.server.Get(busy).SendLoad(BytesOf(types.allocator, 60));
        }

        bed.Server(quiet).SendTell(round);
        // 패스마다 한 패킷이다.
        bed.Pass();
        TestPacket packet;
        bed.Write(packet, 0, 240);
        CHECK(bed.Read(packet) == ErrorCode::None);
        bed.Resolve(packet, true);
        heard = static_cast<int32>(bed.HeardCount(quiet));
        CHECK(heard == round + 1);
    }

    CHECK(bed.Rpcs().PendingCalls(bed.Connection()) > 20);
    bed.Drain();
    CHECK(bed.Heard(quiet, 0, 20));
}

// 구성이 확정되지 않아 큰 RPC가 들어가지 않는다. 그 결말이 오면 이어서 간다.
TEST(NetRpcSpace_StalledCallsResumeWithTheOutcome) {
    ReplicationTypes types;
    for (const bool delivered : {true, false}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Array<RootRef<RpcEvents>> parts(types.allocator);
        for (usize at = 0; at < 60; ++at) {
            CHECK(parts.TryPushBack(bed.server.Make<RpcEvents>()));
            CHECK(bed.server.replication.AddSubobject(object.id, parts[at].Handle(),
                                                      bed.server.context));
        }

        bed.Pass();
        TestPacket structure;
        bed.Write(structure, 0, FullPacket);
        REQUIRE((structure.bytes != 0 && !structure.more));
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1000));
        CHECK(bed.last.drop == NetRpcDrop::None);
        // 쉬는 동안에는 되풀이해 쓰지 않는다.
        for (uint32 pass = 0; pass < 3; ++pass) {
            bed.Pass();
            TestPacket none;
            bed.Write(none, 0, FullPacket);
            CHECK((none.bytes == 0 && !none.more));
        }

        if (delivered) {
            CHECK(bed.Read(structure) == ErrorCode::None);
        }

        bed.Resolve(structure, delivered);
        bed.Drain(0, FullPacket);
        CHECK(bed.HeardCount(object) == 1);
    }
}

// 멈추기 전에 많이 쌓인 것은 빈 순번으로 남지 않는다. 돌아온 뒤의 것이 상한을 온전히 쓴다.
TEST(NetRpcSpace_PausedCallsGiveTheirRoomBack) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = true});
    bed.Server(object).SendTell(0);
    bed.Server(object).SendTell(1);
    bed.Pass();
    TestPacket flying;
    bed.Write(flying);
    // 하나는 잃어서 빈 순번으로 다시 가야 한다.
    for (int32 value = 2; value < 120; ++value) {
        bed.Server(object).SendTell(value);
    }

    CHECK(bed.server.replication.SetOwner(object.id, 0));
    CHECK(bed.SendDrops(NetRpcDrop::OutOfScope) == 118);
    bed.Resolve(flying, false);
    CHECK(bed.SendDrops(NetRpcDrop::OutOfScope) == 120);
    CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
    for (int32 value = 0; value < 250; ++value) {
        bed.Server(object).SendTell(value);
        CHECK(bed.last.drop == NetRpcDrop::None);
    }

    CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);
    bed.Drain();
    CHECK((bed.Heard(object, 0, 250) && bed.Got(StatRpcEmpty) == 2 && logs.errors == 0));
}

// 소유가 바뀌어 처음부터 다시 보내지만 범위는 그대로다. 흐름은 이어진다.
TEST(NetRpcSpace_OwnerChangesKeepTheStream) {
    ReplicationTypes types;
    for (const bool delivered : {true, false}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        bed.Server(object).SendTell(0);
        bed.Pass();
        TestPacket flying;
        bed.Write(flying);
        bed.Server(object).SendTell(1);
        CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
        bed.Server(object).SendTell(2);
        if (delivered) {
            CHECK(bed.Read(flying) == ErrorCode::None);
        }

        bed.Resolve(flying, delivered);
        CHECK(bed.server.replication.SetOwner(object.id, 0));
        bed.Server(object).SendTell(3);
        bed.Drain();
        CHECK((bed.Heard(object, 0, 4) && bed.Got(StatRpcDuplicate) == 0));
    }
}

// 남은 것이 비신뢰뿐이고 낡았다. 그래도 떼어 낸다.
TEST(NetRpcSpace_ExpiredCallsDoNotHoldAStop) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Server(object).SendFlash(1);
    bed.server.replication.StopReplication(object.id, bed.server.context);
    bed.Pass();
    CHECK(bed.Client().host.detached == 0);
    bed.now += 200 * RpcEventBed::MsNs;
    (void)bed.Sync();
    (void)bed.Sync();
    CHECK(bed.SendDrops(NetRpcDrop::UnreliableExpired) == 1);
    CHECK(bed.Client().host.detached == 1);
}

// 범위, 소유, 멈춤, 부분이 바뀌고 패킷이 사라진다. 언제나 있던 객체의 것은 하나도 잃지 않고, 나갔다
// 돌아온 객체의 것은 순서가 바뀌거나 두 번 돌지 않는다.
TEST(NetRpcSpace_RandomChangesKeepTheOrder) {
    ReplicationTypes types;
    for (uint32 seed = 1; seed <= 12; ++seed) {
        RandomStream random(seed * 104'729);
        RpcEventBed bed(types);
        const RpcEventBed::Object objects[] = {
            bed.Add(),
            bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly}),
            bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = true}),
        };
        bool owned[] = {false, true, true};
        int32 called[] = {0, 0, 0};
        auto part = bed.server.Make<RpcEvents>();
        bool added = false;
        struct Flying {
            TestPacket packet;
            bool read = false;
        };
        Array<UniquePtr<Flying>> flying(types.allocator);
        const auto check = [&](uint32 at) noexcept {
            const RpcEvents* mine = bed.On(objects[at]);
            bool ordered = true;
            for (usize next = 1; mine != nullptr && next < mine->log.Size(); ++next) {
                ordered = ordered && mine->log[next - 1] < mine->log[next];
            }

            return ordered;
        };
        constexpr uint32 Rounds = 1'500;
        for (uint32 round = 0; round < Rounds + 400; ++round) {
            const bool busy = round < Rounds;
            for (uint32 at = 1; round == Rounds && at < 3; ++at) {
                // 멈춘 흐름의 빈 순번도 가게 한다.
                CHECK(bed.server.replication.SetOwner(objects[at].id, bed.Connection()));
            }

            for (uint32 at = 0; busy && at < 3; ++at) {
                if (random.NextUInt32Below(2) == 0 &&
                    bed.Rpcs().PendingCalls(bed.Connection()) < 100) {
                    bed.Server(objects[at]).SendTell(called[at]++);
                    CHECK((bed.last.drop == NetRpcDrop::None ||
                           bed.last.drop == NetRpcDrop::NoRecipient));
                }

                if (at != 0 && random.NextUInt32Below(25) == 0) {
                    owned[at] = !owned[at];
                    CHECK(bed.server.replication.SetOwner(objects[at].id,
                                                          owned[at] ? bed.Connection() : 0));
                }
            }

            if (busy && random.NextUInt32Below(40) == 0) {
                CHECK(bed.server.replication.SetOwner(
                    objects[0].id, random.NextUInt32Below(2) == 0 ? bed.Connection() : 0));
            }

            if (busy && random.NextUInt32Below(20) == 0) {
                if (added) {
                    CHECK(bed.server.replication.RemoveSubobject(part.Handle()));
                } else {
                    CHECK(bed.server.replication.AddSubobject(objects[0].id, part.Handle(),
                                                              bed.server.context));
                }

                added = !added;
            }

            if (busy && added && random.NextUInt32Below(3) == 0) {
                bed.server.Get(part).SendTell(0);
            }

            bed.now += RpcEventBed::MsNs;
            bed.Pass();
            auto made = UniquePtr<Flying>::TryMake(types.allocator);
            REQUIRE(made);
            bed.Write(made.Value()->packet, 0, 80 + random.NextUInt32Below(120));
            const bool quiet = made.Value()->packet.bytes == 0;
            if (!quiet) {
                Flying& sent = *made.Value();
                if (!busy || random.NextUInt32Below(4) != 0) {
                    CHECK(bed.Read(sent.packet) == ErrorCode::None);
                    sent.read = true;
                }

                CHECK(flying.TryPushBack(Move(made.Value())));
            }

            for (bool wait = quiet || !busy; !flying.IsEmpty() && (wait || flying.Size() > 6);
                 wait = false) {
                const usize at = random.NextUInt32Below(static_cast<uint32>(flying.Size()));
                const bool known = flying[at]->read && (!busy || random.NextUInt32Below(5) != 0);
                bed.Resolve(flying[at]->packet, known);
                CHECK(flying.TryRemoveAt(at));
            }

            CHECK((bed.IsBalanced() && check(0) && check(1) && check(2)));
        }

        CHECK((flying.IsEmpty() && bed.Rpcs().PendingCalls(bed.Connection()) == 0));
        CHECK(bed.Heard(objects[0], 0, called[0]));
        CHECK((bed.Client().replication.WaitingRpcCount() == 0 && called[0] > 300));
        CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);
    }
}

} // namespace net_rpc_event_space_tests_file
} // namespace rocks::net::test
