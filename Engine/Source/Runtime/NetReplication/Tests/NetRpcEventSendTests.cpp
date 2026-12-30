#include "NetRpcEventTestSupport.h"

#include "../Private/NetRpcWire.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/NFailAllocator.h>

// 서버가 클라이언트로 보내는 RPC의 받을 연결, 순서, 상한, 손실이다(Docs/Design/GameNetworking
// 8.14·8.15절).
namespace rocks::net::test {
namespace net_rpc_event_send_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    for (usize at = 0; at < count; ++at) {
        bytes[at] = static_cast<uint8>(at * 7 + 1);
    }

    return bytes;
}

TEST(NetRpcEvents_ReachTheRightConnections) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 3});
    const auto object = bed.Add({.owner = 1});
    RpcEvents& events = bed.Server(object);
    events.SendTell(1);
    CHECK(bed.last.drop == NetRpcDrop::None);
    events.SendTellOthers(2);
    events.SendAnswer(3);
    CHECK(bed.Sent(StatRpcEnqueued) == 3 + 2 + 1);
    CHECK(events.log.IsEmpty()); // 서버에서는 돌지 않는다
    (void)bed.Sync();
    CHECK(bed.Heard(object, 1, 2, 0));
    CHECK((bed.HeardCount(object, 1) == 2 && bed.On(object, 1)->log[0] == 1));
    CHECK(bed.On(object, 1)->log[1] == 3);
    CHECK(bed.Heard(object, 1, 2, 2));
    CHECK(bed.Sent(StatRpcConfirmed) == 6);
    for (uint32 at = 0; at < 3; ++at) {
        CHECK(bed.Rpcs().PendingCalls(bed.Connection(at)) == 0);
    }
}

TEST(NetRpcEvents_CallsWithoutReceiversAreRefused) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto unowned = bed.Add();
    bed.Server(unowned).SendAnswer(1);
    CHECK(bed.last.drop == NetRpcDrop::NoOwner);
    bed.Server(unowned).SendAsk(1);
    CHECK(bed.last.drop == NetRpcDrop::WrongSide);

    // 하나뿐인 연결이 소유자다.
    const auto owned = bed.Add({.owner = 0});
    bed.Server(owned).SendTellOthers(1);
    CHECK(bed.last.drop == NetRpcDrop::NoRecipient);

    // 아무도 보지 못하는 객체다.
    const auto hidden = bed.Add({.filter = NetObjectFilter::OwnerOnly});
    bed.Server(hidden).SendTell(1);
    CHECK(bed.last.drop == NetRpcDrop::NoRecipient);

    auto loose = bed.server.Make<RpcEvents>();
    bed.server.Get(loose).SendTell(1);
    CHECK(bed.last.drop == NetRpcDrop::NotRegistered);
    CHECK(bed.Sent(StatRpcEnqueued) == 0);
    (void)bed.Sync();
    CHECK((bed.HeardCount(owned) == 0 && bed.Got(StatRpcReceived) == 0));
}

// 필드가 그대로여도 나가고, 다 나간 뒤에는 조용하다.
TEST(NetRpcEvents_NeedNoFieldChange) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    CHECK(bed.Sync() == 0);
    bed.Server(object).SendTell(1);
    CHECK((bed.Sync() == 1 && bed.Heard(object, 1, 1)));
    bed.Server(object).SendFlash(2);
    CHECK((bed.Sync() == 1 && bed.Heard(object, 1, 2)));
    CHECK((bed.Sync() == 0 && bed.Sent(StatRpcUnreliableSent) == 1));

    // 값과 함께면 레코드 하나다. 본문은 그 값을 본다.
    RpcEvents& events = bed.Server(object);
    events.score = 7;
    bed.server.Mark(object.root.Handle(), "score");
    events.SendTell(3);
    bed.On(object)->hook = [](RpcEvents& mine, int32, void*) noexcept { CHECK(mine.score == 7); };
    CHECK((bed.Sync() == 1 && bed.Heard(object, 1, 3)));
}

// 생성이 확정되기 전에 부른 것은 생성과 함께 간다.
TEST(NetRpcEvents_TravelWithTheCreation) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    bed.Pass();
    bed.Server(object).SendTell(1);
    CHECK(bed.last.drop == NetRpcDrop::None);
    bed.Server(object).SendFlash(2);
    TestPacket packet;
    bed.Write(packet);
    CHECK((packet.bytes != 0 && !packet.more));
    CHECK(bed.Read(packet) == ErrorCode::None);
    CHECK(bed.Heard(object, 1, 2));
    // 확정을 잃었다. 신뢰 RPC는 다시 가지만 한 번만 돈다.
    bed.Resolve(packet, false);
    bed.Server(object).SendTell(3);
    (void)bed.Sync();
    CHECK((bed.Heard(object, 1, 3) && bed.Got(StatRpcDuplicate) == 1));
    CHECK((bed.Sent(StatRpcResent) == 1 && bed.Sent(StatRpcConfirmed) == 2));
}

// 잃고 뒤섞이고 겹쳐도 순서대로 한 번씩 돈다. 순번이 여러 바퀴를 돈다.
TEST(NetRpcEvents_KeepOrderOverABadLink) {
    ReplicationTypes types;
    for (uint32 seed = 1; seed <= 6; ++seed) {
        RandomStream random(seed * 7919);
        RpcEventBed bed(types);
        const auto first = bed.Add();
        const auto second = bed.Add();
        constexpr int32 Calls = 300;
        int32 calledFirst = 0;
        int32 calledSecond = 0;
        struct Flying {
            TestPacket packet;
            bool read = false;
        };
        Array<UniquePtr<Flying>> flying(types.allocator);
        for (uint32 round = 0; round < 4'000; ++round) {
            for (uint32 burst = random.NextUInt32Below(6); burst != 0; --burst) {
                const bool one = random.NextUInt32Below(2) == 0;
                int32& called = one ? calledFirst : calledSecond;
                // 창보다 많이 밀리지만 상한은 넘지 않는다.
                if (called < Calls && bed.Rpcs().PendingCalls(bed.Connection()) < 100) {
                    bed.Server(one ? first : second).SendTell(called++);
                    CHECK(bed.last.drop == NetRpcDrop::None);
                }
            }

            bed.now += RpcEventBed::MsNs;
            bed.Pass();
            auto made = UniquePtr<Flying>::TryMake(types.allocator);
            REQUIRE(made);
            bed.Write(made.Value()->packet, 0, 60 + random.NextUInt32Below(80));
            const bool quiet = made.Value()->packet.bytes == 0; // 확정을 기다린다
            if (!quiet) {
                // 받는 쪽은 순서대로만 읽는다. 사라진 것은 읽지 않는다.
                Flying& sent = *made.Value();
                if (random.NextUInt32Below(4) != 0) {
                    CHECK(bed.Read(sent.packet) == ErrorCode::None);
                    sent.read = true;
                }

                CHECK(flying.TryPushBack(Move(made.Value())));
            }

            // 결말은 늦게, 뒤섞여 온다. 받았는데 잃은 것으로 알기도 한다.
            for (bool wait = quiet; !flying.IsEmpty() && (wait || flying.Size() > 6);
                 wait = false) {
                const usize at = random.NextUInt32Below(static_cast<uint32>(flying.Size()));
                const bool known = flying[at]->read && random.NextUInt32Below(5) != 0;
                bed.Resolve(flying[at]->packet, known);
                CHECK(flying.TryRemoveAt(at));
            }

            CHECK(bed.IsBalanced());
            if (calledFirst == Calls && calledSecond == Calls && flying.IsEmpty() &&
                bed.Rpcs().PendingCalls(bed.Connection()) == 0) {
                break;
            }
        }

        CHECK((bed.Heard(first, 0, Calls) && bed.Heard(second, 0, Calls)));
        CHECK((bed.Got(StatRpcDuplicate) != 0 && bed.Sent(StatRpcResent) != 0));
        CHECK(bed.Client().replication.WaitingRpcCount() == 0);
    }
}

// 앞의 것이 사라지면 뒤의 것을 붙잡는다. 다른 객체는 그대로 돈다.
TEST(NetRpcEvents_ALossHoldsOnlyItsObject) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto one = bed.Add();
    const auto other = bed.Add();
    TestPacket lost;
    bed.Server(one).SendTell(1);
    bed.Pass();
    bed.Write(lost);
    TestPacket next;
    bed.Server(one).SendTell(2);
    bed.Server(other).SendTell(1);
    bed.Pass();
    bed.Write(next);
    CHECK(bed.Read(next) == ErrorCode::None);
    CHECK((bed.HeardCount(one) == 0 && bed.Heard(other, 1, 1)));
    CHECK((bed.Client().replication.WaitingRpcCount() == 1));
    CHECK(bed.Client().stats.Value(StatRpcWaiting) == 1.0);
    bed.Resolve(next, true);
    bed.Resolve(lost, false);
    (void)bed.Sync();
    CHECK(bed.Heard(one, 1, 2));
    CHECK(bed.Client().stats.Value(StatRpcWaiting) == 0.0);
}

TEST(NetRpcEvents_OnlyAWindowIsInFlight) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    for (int32 value = 0; value < 40; ++value) {
        bed.Server(object).SendTell(value);
    }

    bed.Pass();
    TestPacket first;
    bed.Write(first, 0, 1200);
    CHECK(!first.more);
    TestPacket empty;
    bed.Write(empty, 0, 1200);
    CHECK(empty.bytes == 0);
    CHECK(bed.Read(first) == ErrorCode::None);
    CHECK(bed.Heard(object, 0, static_cast<int32>(NetRpcWindow)));
    bed.Resolve(first, true);
    (void)bed.Sync();
    CHECK(bed.Heard(object, 0, 40));
}

// 많이 부르는 객체 하나가 다른 객체를 굶기지 않는다.
TEST(NetRpcEvents_ManyCallsDoNotStarveOthers) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto busy = bed.Add();
    const auto quiet = bed.Add();
    for (int32 value = 0; value < 30; ++value) {
        bed.Server(busy).SendLoad(BytesOf(types.allocator, 60));
    }

    bed.Server(quiet).SendTell(1);
    bed.Pass();
    TestPacket packets[2];
    for (TestPacket& packet : packets) {
        bed.Write(packet, 0, 200);
        CHECK(bed.Read(packet) == ErrorCode::None);
        bed.Resolve(packet, true);
    }

    CHECK((bed.Heard(quiet, 1, 1) && bed.HeardCount(busy) < 30));
    (void)bed.Sync(200);
    CHECK(bed.HeardCount(busy) == 30);
}

// 가장 큰 인자가 가장 불리한 레코드에도 들어간다. 그보다 크면 부른 자리에서 안다.
TEST(NetRpcEvents_TheLargestArgumentAlwaysFits) {
    ReplicationTypes types;
    // 머리가 가장 큰 설정이다: 경계 표식, 합, 가장 큰 번호.
    RpcEventBed bed(
        types, {.settings = {.maxLargeBytes = 0},
                .server = {.maxObjects = 1'048'576, .recordGuards = true, .checksumInterval = 1},
                .client = {.recordGuards = true, .checksum = true}});
    const auto object = bed.Add();
    usize largest = 0;
    for (usize count = 1200; count != 0; --count) {
        bed.Server(object).SendLoad(BytesOf(types.allocator, count));
        if (bed.last.drop == NetRpcDrop::None) {
            largest = count;
            break;
        }

        CHECK(bed.last.drop == NetRpcDrop::TooLarge);
    }

    CHECK((largest > 1000 && largest * 8 <= NetStateRpcMaxArgumentBits));
    // 앞에 다른 frame이 없는 패킷이 보장하는 크기만 준다.
    (void)bed.Sync(NetGuaranteedContentBytes + TestLeadingBytes);
    REQUIRE(bed.HeardCount(object) == 1);
    const Array<uint8> expected = BytesOf(types.allocator, largest);
    const Array<uint8>& heard = bed.On(object)->blob;
    REQUIRE(heard.Size() == expected.Size());
    bool same = true;
    for (usize at = 0; at < expected.Size(); ++at) {
        same = same && heard[at] == expected[at];
    }

    CHECK(same);
}

TEST(NetRpcEvents_UnreliableOnesExpire) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    // 첫 패스는 아무리 늦어도 해 본다.
    bed.Server(object).SendFlash(1);
    bed.now += 5'000 * RpcEventBed::MsNs;
    (void)bed.Sync();
    CHECK(bed.Heard(object, 1, 1));

    bed.Server(object).SendFlash(2);
    bed.Pass();
    bed.now += 99 * RpcEventBed::MsNs;
    bed.Pass();
    CHECK(bed.SendDrops(NetRpcDrop::UnreliableExpired) == 0);
    bed.now += 1 * RpcEventBed::MsNs;
    bed.Pass();
    CHECK(bed.SendDrops(NetRpcDrop::UnreliableExpired) == 1);
    CHECK((bed.Sync() == 0 && bed.HeardCount(object) == 1));

    // 넘치면 오래된 것부터 버린다.
    for (int32 value = 0; value < 20; ++value) {
        bed.Server(object).SendFlash(value);
    }

    CHECK(bed.SendDrops(NetRpcDrop::UnreliableExpired) == 1 + 4);
    (void)bed.Sync();
    REQUIRE(bed.HeardCount(object) == 1 + NetRpcOutbox::MaxUnreliable);
    CHECK((bed.On(object)->log[1] == 4 && bed.On(object)->log.Last() == 19));
}

// 사라진 비신뢰 RPC는 다시 가지 않는다.
TEST(NetRpcEvents_LostUnreliableOnesStayLost) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Server(object).SendFlash(1);
    bed.Pass();
    TestPacket lost;
    bed.Write(lost);
    REQUIRE(lost.bytes != 0);
    bed.Resolve(lost, false);
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    CHECK(bed.Heard(object, 2, 1));
    CHECK(bed.Sent(StatRpcUnreliableSent) == 1);
}

// 범위를 나가면 버리고, 돌아온 객체는 새 회차로 듣는다. 파괴가 닿았든 사라졌든 같다.
TEST(NetRpcEvents_LeavingTheScopeDropsThem) {
    ReplicationTypes types;
    for (const bool arrived : {false, true}) {
        RpcEventBed bed(types);
        const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly});
        const auto own = [&](bool owned) noexcept {
            CHECK(bed.server.replication.SetOwner(object.id, owned ? bed.Connection() : 0));
        };
        bed.Server(object).SendTell(1);
        (void)bed.Sync();
        CHECK(bed.Heard(object, 1, 1));

        TestPacket flying;
        bed.Server(object).SendTell(2);
        bed.Pass();
        bed.Write(flying);
        bed.Server(object).SendTell(3);
        own(false);
        CHECK(bed.SendDrops(NetRpcDrop::OutOfScope) == 2);
        bed.Server(object).SendTell(4);
        CHECK(bed.last.drop == NetRpcDrop::NoRecipient);
        TestPacket destroy;
        bed.Write(destroy);
        own(true);
        bed.Server(object).SendTell(5);
        CHECK(bed.last.drop == NetRpcDrop::None);
        if (arrived) {
            CHECK(bed.Read(destroy) == ErrorCode::None);
            CHECK(bed.On(object) == nullptr);
        }

        (void)bed.Sync();
        // 늦은 결말이 새 회차의 같은 순번을 확정하지 않는다.
        bed.Server(object).SendTell(6);
        bed.Pass();
        TestPacket held;
        bed.Write(held);
        bed.Resolve(flying, true);
        bed.Resolve(destroy, arrived);
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 1);
        bed.Resolve(held, false);
        (void)bed.Sync();
        const RpcEvents* mine = bed.On(object);
        REQUIRE(mine != nullptr);
        const usize old = arrived ? 0 : 1; // 있던 객체에 이어 썼으면 앞의 것도 남아 있다
        REQUIRE(mine->log.Size() == old + 2);
        CHECK((mine->log[old] == 5 && mine->log[old + 1] == 6));
    }
}

// 멈춘 객체의 기다리던 것은 빈 순번이 된다. 돌아온 뒤의 것이 막히지 않는다.
TEST(NetRpcEvents_PausedObjectsForgetWaitingOnes) {
    ReplicationTypes types;
    for (const bool delivered : {true, false}) {
        RpcEventBed bed(types);
        const auto object =
            bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = true});
        TestPacket flying;
        bed.Server(object).SendTell(1);
        bed.Pass();
        bed.Write(flying);
        bed.Server(object).SendTell(2);
        bed.Server(object).SendFlash(3);
        CHECK(bed.server.replication.SetOwner(object.id, 0));
        CHECK(bed.SendDrops(NetRpcDrop::OutOfScope) == 2);
        bed.Server(object).SendTell(4);
        CHECK(bed.last.drop == NetRpcDrop::NoRecipient);
        CHECK(bed.Sync() == 0);
        if (delivered) {
            CHECK(bed.Read(flying) == ErrorCode::None);
        }

        bed.Resolve(flying, delivered);
        CHECK(bed.SendDrops(NetRpcDrop::OutOfScope) == (delivered ? 2 : 3));
        CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
        bed.Server(object).SendTell(5);
        (void)bed.Sync();
        const RpcEvents* mine = bed.On(object);
        REQUIRE(mine->log.Size() == (delivered ? 2 : 1));
        CHECK((mine->log.Last() == 5 && bed.Got(StatRpcEmpty) == (delivered ? 0 : 1)));
        CHECK(bed.Client().replication.WaitingRpcCount() == 0);
    }
}

// 부른 부분이 없어지면 그것만 빠진다.
TEST(NetRpcEvents_RemovedPartsDoNotBlockTheRest) {
    ReplicationTypes types;
    for (const bool flew : {false, true}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        auto part = bed.server.Make<RpcEvents>();
        CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
        (void)bed.Sync();
        const RpcEvents* theirs = bed.Client().Get<RpcEvents>(object.id, 1);
        REQUIRE(theirs != nullptr);
        bed.server.Get(part).SendTell(1);
        (void)bed.Sync();
        CHECK((theirs->log.Size() == 1 && bed.HeardCount(object) == 0));

        bed.server.Get(part).SendTell(2);
        TestPacket lost;
        if (flew) {
            bed.Pass();
            bed.Write(lost);
        }

        bed.Server(object).SendTell(3);
        CHECK(bed.server.replication.RemoveSubobject(part.Handle()));
        bed.Pass();
        CHECK(bed.SendDrops(NetRpcDrop::PartGone) == (flew ? 0 : 1));
        if (flew) {
            bed.Resolve(lost, false);
        }

        (void)bed.Sync();
        CHECK((bed.Heard(object, 3, 1) && bed.SendDrops(NetRpcDrop::PartGone) == 1));
        CHECK(bed.Got(StatRpcEmpty) == 1);
    }
}

// 부분을 빼기 직전에 부른 신뢰 RPC는 가지 못한다. 조용히 잃지 않는다. 경고는 1초에 하나다.
TEST(NetRpcEvents_CallsLostWithPartsAreTold) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto lose = [&](bool reliable, uint64 laterNs = 0) noexcept {
        auto part = bed.server.Make<RpcEvents>();
        CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
        (void)bed.Sync();
        if (reliable) {
            bed.server.Get(part).SendTell(1);
        } else {
            bed.server.Get(part).SendFlash(1);
        }

        CHECK(bed.server.replication.RemoveSubobject(part.Handle()));
        bed.now += laterNs;
        bed.Pass();
    };
    lose(false);
    CHECK((logs.warnings == 0 && bed.SendDrops(NetRpcDrop::PartGone) == 1));
    lose(true);
    CHECK((logs.warnings == 1 && text.View().Contains("RpcEvents::Tell x1")));
    lose(true);
    lose(true);
    CHECK((logs.warnings == 1 && bed.SendDrops(NetRpcDrop::PartGone) == 4));
    bed.now += 1'000 * RpcEventBed::MsNs;
    bed.Pass();
    CHECK((logs.warnings == 2 && text.View().Contains("2 more reliable RPCs were lost")));
    bed.now += 1'000 * RpcEventBed::MsNs;
    bed.Pass();
    CHECK(logs.warnings == 2);
    lose(true);
    lose(true);
    lose(true, 1'000 * RpcEventBed::MsNs);
    CHECK((logs.warnings == 4 && text.View().Contains("1 others were lost this way")));
    CHECK((logs.errors == 0 && bed.Got(StatRpcReceived) == 0));
}

// 부분이 더해진 레코드에 그 부분의 RPC가 함께 간다.
TEST(NetRpcEvents_NewPartsHearTheFirstCall) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    auto part = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
    bed.server.Get(part).SendTell(1);
    CHECK(bed.last.drop == NetRpcDrop::None);
    CHECK(bed.Sync() == 1);
    const RpcEvents* theirs = bed.Client().Get<RpcEvents>(object.id, 1);
    REQUIRE(theirs != nullptr);
    CHECK((theirs->log.Size() == 1 && theirs->log[0] == 1));
}

TEST(NetRpcEvents_TooManyCallsFailTheConnection) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types, {.clients = 2});
    const auto object = bed.Add();
    // 첫 클라이언트는 확정하지 않는다.
    for (usize call = 0; call < NetRpcOutbox::MaxStreamCalls; ++call) {
        bed.Server(object).SendTell(static_cast<int32>(call));
        if (call == NetRpcOutbox::MaxStreamCalls / 2) {
            CHECK(logs.warnings == 2); // 절반을 넘었다고 연결마다 한 번 알린다
            bed.Drain(1);
        }
    }

    CHECK((logs.warnings == 2 && logs.errors == 0));
    CHECK(bed.Rpcs().FailureOf(bed.Connection(0)) == NetRpcOutboxFailure::None);
    bed.Server(object).SendTell(1'000);
    CHECK((logs.errors == 1 && bed.last.drop == NetRpcDrop::None));
    CHECK(bed.Rpcs().FailureOf(bed.Connection(0)) == NetRpcOutboxFailure::Overflow);
    CHECK(bed.Rpcs().FailureOf(bed.Connection(1)) == NetRpcOutboxFailure::None);
    CHECK(bed.SendDrops(NetRpcDrop::Disconnected) == 1);

    // 그 연결은 이제 받지 않고, 다른 연결은 그대로다.
    bed.Server(object).SendTell(1'001);
    CHECK((bed.last.drop == NetRpcDrop::None && logs.errors == 1));
    bed.Drain(1);
    CHECK(bed.HeardCount(object, 1) == NetRpcOutbox::MaxStreamCalls + 2);
}

TEST(NetRpcEvents_TooManyBytesFailTheConnection) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    // 객체 하나의 상한은 64 KiB, 연결 전체는 설정이다.
    for (const bool whole : {false, true}) {
        RpcEventBed bed(types, {.settings = {.maxPendingBytes = whole ? 10'000u : 1'000'000u}});
        const RpcEventBed::Object objects[] = {bed.Add(), bed.Add()};
        usize bytes = 0;
        for (uint32 call = 0; bytes < 100'000; ++call) {
            bed.Server(objects[whole ? call % 2 : 0]).SendLoad(BytesOf(types.allocator, 900));
            if (bed.Rpcs().FailureOf(bed.Connection()) != NetRpcOutboxFailure::None) {
                break;
            }

            bytes += 900;
        }

        const usize limit = whole ? 10'000 : NetRpcOutbox::MaxStreamBytes;
        CHECK((bytes <= limit && bytes + 1'000 > limit));
        CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::Overflow);
    }

    CHECK((logs.errors == 2 && logs.warnings == 2));
}

// 부른 자리에서 메모리가 없으면, 신뢰 RPC는 연결을 실패로 만들고 비신뢰는 버린다.
TEST(NetRpcEvents_CallsWithoutMemoryAreNotSilent) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    for (const bool reliable : {true, false}) {
        uint32 failures = 0;
        bool finished = false;
        for (uint64 attempt = 1; !finished && attempt < 100; ++attempt) {
            RpcEventBed bed(types, {.clients = 2});
            const auto object = bed.Add();
            failing.FailOnAttempt(attempt);
            if (reliable) {
                bed.Server(object).SendTell(1);
            } else {
                bed.Server(object).SendFlash(1);
            }

            finished = failing.Attempts() < attempt;
            failing.DisableFailure();
            failures += finished ? 0 : 1;
            uint32 failed = 0;
            for (uint32 at = 0; at < 2; ++at) {
                failed +=
                    bed.Rpcs().FailureOf(bed.Connection(at)) == NetRpcOutboxFailure::Memory ? 1 : 0;
            }

            const uint64 dropped = bed.SendDrops(NetRpcDrop::NoMemory);
            const bool refused = bed.last.drop == NetRpcDrop::NoMemory;
            CHECK((refused || bed.last.drop == NetRpcDrop::None));
            CHECK(((refused || dropped != 0) != finished));
            CHECK(failed == (!reliable ? 0 : refused ? 2 : dropped));
            (void)bed.Sync();
            const usize heard = bed.HeardCount(object, 0) + bed.HeardCount(object, 1);
            CHECK(heard == (refused ? 0 : 2 - dropped));
        }

        CHECK((finished && failures >= 3));
    }
}

// 더는 복제하지 않는다고 해도 부른 것은 간다.
TEST(NetRpcEvents_StoppingWaitsForThem) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    bed.Server(object).SendTell(2);
    bed.server.replication.StopReplication(object.id, bed.server.context);
    // 더 부를 수는 없지만 부른 것은 간다. 떼어 내라는 말은 그 뒤다.
    bed.Server(object).SendTell(3);
    CHECK(bed.last.drop == NetRpcDrop::NotRegistered);
    TestPacket first;
    bed.Pass();
    bed.Write(first);
    CHECK(bed.Read(first) == ErrorCode::None);
    RpcEvents* mine = bed.On(object);
    REQUIRE(mine != nullptr);
    CHECK((bed.Heard(object, 1, 2) && bed.Client().host.detached == 0));
    TestPacket none;
    bed.Write(none);
    CHECK(none.bytes == 0);
    bed.Resolve(first, false);
    bed.Drain();
    (void)bed.Sync();
    CHECK((bed.Client().host.detached == 1 && mine->log.Size() == 2));
    CHECK(bed.Sent(StatRpcConfirmed) == 2);
}

// 패킷에 들어가지 않는 객체의 것은 메시지에 함께 실린다. 메시지가 가는 동안 부른 것은 그 뒤에 간다.
TEST(NetRpcEvents_FollowALargeRecord) {
    ReplicationTypes types;
    for (const bool fresh : {true, false}) {
        RpcEventBed bed(types);
        auto root = bed.server.Make<ReplicatedInventory>();
        auto part = bed.server.Make<RpcEvents>();
        const NetObjectId id = bed.Register(root.Handle(), {});
        CHECK(bed.server.replication.AddSubobject(id, part.Handle(), bed.server.context));
        if (!fresh) {
            (void)bed.Sync();
        }

        for (int32 value = 0; value < 500; ++value) {
            REQUIRE(bed.server.Get(root).order.TryPushBack(value));
        }

        bed.server.Mark(root.Handle(), "order");
        bed.Pass();
        bed.server.Get(part).SendTell(1);
        CHECK(bed.last.drop == NetRpcDrop::None);
        TestPacket packet;
        bed.Write(packet, 0, NetMaxBodyBytes);
        CHECK(packet.bytes == 0);
        TestMessages messages(types.allocator);
        CHECK(bed.server.replication.SendLargeRecords(bed.Connection(), messages,
                                                      bed.server.context) == 1);
        bed.server.Get(part).SendTell(2);
        bed.Pass();
        bed.Write(packet, 0, NetMaxBodyBytes);
        CHECK((packet.bytes == 0 && bed.Rpcs().PendingCalls(bed.Connection()) == 2));
        CHECK(messages.DeliverNext(bed.server, bed.Client(), bed.Connection()));
        const RpcEvents* mine = bed.Client().Get<RpcEvents>(id, 1);
        REQUIRE(mine != nullptr);
        CHECK((mine->log.Size() == 1 && bed.Rpcs().PendingCalls(bed.Connection()) == 1));
        bed.Drain();
        CHECK((mine->log.Size() == 2 && mine->log[0] == 1 && mine->log[1] == 2));
    }
}

// 메시지로도 보낼 수 없는 객체의 것은 버린다. 줄어들면 다시 받는다.
TEST(NetRpcEvents_BlockedObjectsTakeNoCalls) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    auto root = bed.server.Make<ReplicatedInventory>();
    auto part = bed.server.Make<RpcEvents>();
    const NetObjectId id = bed.Register(root.Handle(), {});
    CHECK(bed.server.replication.AddSubobject(id, part.Handle(), bed.server.context));
    (void)bed.Sync();
    bed.server.Get(part).SendTell(1);
    (void)bed.Sync();
    const RpcEvents* mine = bed.Client().Get<RpcEvents>(id, 1);
    REQUIRE(mine != nullptr);
    CHECK(mine->log.Size() == 1);

    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(bed.server.Get(root).order.TryPushBack(value));
    }

    bed.server.Mark(root.Handle(), "order");
    bed.Pass();
    bed.server.Get(part).SendTell(2);
    TestPacket packet;
    bed.Write(packet, 0, NetMaxBodyBytes);
    TestMessages messages(types.allocator);
    messages.failure = ErrorCode::InvalidArgument;
    CHECK(bed.server.replication.SendLargeRecords(bed.Connection(), messages, bed.server.context) ==
          0);
    CHECK((logs.errors == 1 && bed.SendDrops(NetRpcDrop::ObjectTooLarge) == 1));
    bed.server.Get(part).SendTell(3);
    bed.server.Get(part).SendFlash(4);
    CHECK(bed.SendDrops(NetRpcDrop::ObjectTooLarge) == 3);
    CHECK(bed.IsBalanced());

    bed.server.Get(root).order.Clear();
    bed.server.Mark(root.Handle(), "order");
    (void)bed.Sync(NetMaxBodyBytes);
    bed.server.Get(part).SendTell(5);
    CHECK(bed.last.drop == NetRpcDrop::None);
    bed.Drain();
    CHECK((mine->log.Size() == 2 && mine->log[1] == 5));
    CHECK(bed.Client().replication.WaitingRpcCount() == 0);
}

TEST(NetRpcEvents_LeavingConnectionsAreCounted) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 2});
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    bed.Server(object).SendFlash(2);
    bed.server.replication.RemoveConnection(bed.Connection(1));
    CHECK(bed.SendDrops(NetRpcDrop::Disconnected) == 2);
    bed.Pass();
    (void)Deliver(bed.server, bed.Client(0), bed.Connection(0));
    CHECK(bed.Heard(object, 1, 2, 0));
}

// World가 끝난다. 등록을 풀기 앞에 끝내면 까닭이 하나다. 늦게 온 결말은 아무것도 바꾸지 않는다.
TEST(NetRpcEvents_TheEndOfTheWorldIsOneReason) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    bed.Pass();
    TestPacket packet;
    bed.Write(packet);
    bed.Server(object).SendTell(2);
    bed.Server(object).SendFlash(3);
    CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 3);
    bed.Rpcs().End();
    bed.Rpcs().End();
    CHECK((bed.SendDrops(NetRpcDrop::WorldEnded) == 3 && bed.IsBalanced()));
    CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
    bed.Resolve(packet, true);
    bed.server.replication.Unregister(object.id);
    CHECK((bed.SendDrops(NetRpcDrop::WithObject) == 0 && bed.Sent(StatRpcConfirmed) == 0));
}

} // namespace net_rpc_event_send_tests_file
} // namespace rocks::net::test
