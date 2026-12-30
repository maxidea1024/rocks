#include "NetRpcEventTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/NetMemory.h>

// 신뢰 RPC의 인자가 가리키는 객체를 받는 쪽이 알 때까지 기다리는 규칙이다
// (Docs/Design/GameNetworking 8.15절의 "인자가 가리키는 객체").
namespace rocks::net::test {
namespace net_rpc_event_target_tests_file {

using namespace reflection_fixture;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

void Show(RpcEventBed& bed, RpcEvents& from, ObjectHandle other) noexcept {
    from.SendShow(WeakObjectRef<Object>(other), Name(), {}, SoftObjectRef<>(NetAllocator()));
    CHECK(bed.last.drop == NetRpcDrop::None);
}

// 마지막 Show가 가리킨 것이 이쪽의 target인지다.
bool Shown(RpcEventBed& bed, const RpcEventBed::Object& object, NetObjectId target,
           usize part = 0) noexcept {
    const RpcEvents* mine = bed.On(object);
    const NetClientReplication& client = bed.Client().replication;
    const NetStateRef ref = client.StateOf(target, part);
    return mine != nullptr && ref.IsValid() && !mine->target.IsNull() &&
           mine->target == client.Store().Object(ref);
}

// 새 객체의 생성이 다른 패킷에 실려 늦거나 사라진다. 그 뒤에 부른 것까지 순서대로 기다린다.
TEST(NetRpcTarget_WaitsForTheCreation) {
    ReplicationTypes types;
    for (const bool lost : {false, true}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const auto fresh = bed.Add({.sync = false});
        Show(bed, bed.Server(object), fresh.root.Handle());
        bed.Server(object).SendTell(1);
        bed.Server(object).SendFlash(2); // 비신뢰는 기다리지 않는다
        bed.Pass();
        TestPacket creation;
        bed.Write(creation);
        CHECK((creation.bytes != 0 && !creation.more));
        if (!lost) {
            CHECK(bed.Read(creation) == ErrorCode::None);
        }

        // 결말을 모르는 동안에는 아무것도 되풀이하지 않는다.
        for (uint32 pass = 0; pass < 3; ++pass) {
            bed.Pass();
            TestPacket none;
            bed.Write(none);
            CHECK((none.bytes == 0 && !none.more));
        }

        CHECK(bed.HeardCount(object) == (lost ? 0 : 1));
        bed.Resolve(creation, !lost);
        // 필드가 바뀌지 않아도 스스로 나간다.
        bed.Drain();
        const RpcEvents* mine = bed.On(object);
        REQUIRE(mine != nullptr);
        CHECK(mine->log.Size() == (lost ? 2 : 3));
        CHECK((mine->log[mine->log.Size() - 2] == 0 && mine->log.Last() == 1));
        CHECK((Shown(bed, object, fresh.id) && bed.Got(StatRpcUnresolvedArg) == 0));
    }
}

// 등록했지만 첫 송신 패스 전이다. 연결마다의 기록은 아직 없다.
TEST(NetRpcTarget_WaitsForTheFirstPass) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Pass();
    const auto fresh = bed.Add({.sync = false});
    Show(bed, bed.Server(object), fresh.root.Handle());
    TestPacket none;
    bed.Write(none);
    CHECK((none.bytes == 0 && bed.Rpcs().PendingCalls(bed.Connection()) == 1));
    bed.Drain();
    CHECK((bed.HeardCount(object) == 1 && Shown(bed, object, fresh.id)));
}

// 실행 중에 더한 부분이다. 객체는 이미 있어도 그 부분의 구성은 아직 닿지 않았다.
TEST(NetRpcTarget_WaitsForAnAddedPart) {
    ReplicationTypes types;
    for (const bool lost : {false, true}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const auto other = bed.Add();
        auto part = bed.server.Make<RpcEvents>();
        CHECK(bed.server.replication.AddSubobject(other.id, part.Handle(), bed.server.context));
        bed.Pass();
        TestPacket structure;
        bed.Write(structure);
        REQUIRE(structure.bytes != 0);
        Show(bed, bed.Server(object), part.Handle());
        bed.Pass();
        TestPacket none;
        bed.Write(none);
        CHECK(none.bytes == 0);
        if (!lost) {
            CHECK(bed.Read(structure) == ErrorCode::None);
        }

        bed.Resolve(structure, !lost);
        bed.Drain();
        CHECK((bed.HeardCount(object) == 1 && Shown(bed, object, other.id, 1)));
    }
}

// 자기와 자기의 새 부분은 기다리지 않는다. 이 RPC를 싣는 레코드가 먼저 알린다.
TEST(NetRpcTarget_ItsOwnPartsNeedNoWait) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    Show(bed, bed.Server(object), object.root.Handle());
    (void)bed.Sync();
    CHECK((bed.HeardCount(object) == 1 && Shown(bed, object, object.id)));
    auto part = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
    Show(bed, bed.Server(object), part.Handle());
    bed.Pass();
    TestPacket packet;
    bed.Write(packet);
    CHECK(bed.Read(packet) == ErrorCode::None);
    bed.Resolve(packet, true);
    CHECK((bed.HeardCount(object) == 2 && Shown(bed, object, object.id, 1)));
}

// 서로를 가리키는 새 객체 둘이다. 서로 막지 않는다.
TEST(NetRpcTarget_NewObjectsMayPointAtEachOther) {
    ReplicationTypes types;
    for (const usize capacity : {TestPacketBytes, usize{60}}) {
        RpcEventBed bed(types);
        const auto first = bed.Add({.sync = false});
        const auto second = bed.Add({.sync = false});
        Show(bed, bed.Server(first), second.root.Handle());
        Show(bed, bed.Server(second), first.root.Handle());
        (void)bed.Sync(capacity); // 등록되기 전에 불러서 쥐고 있던 것이다
        bed.Drain(0, capacity);
        CHECK((Shown(bed, first, second.id) && Shown(bed, second, first.id)));
        CHECK(bed.Got(StatRpcUnresolvedArg) == 0);
    }
}

// 기다리던 것이 이 연결에 생기지 않게 됐다. 풀고 null로 돈다.
TEST(NetRpcTarget_ObjectsThatWillNotComeAreNull) {
    enum class End : uint8 {
        Unregister,
        LeaveScope,
        Stop,
        Block,
    };
    ReplicationTypes types;
    for (const End end : {End::Unregister, End::LeaveScope, End::Stop, End::Block}) {
        LogCounter logs(types.allocator);
        RpcEventBed bed(types);
        const auto object = bed.Add();
        auto fresh = bed.server.Make<ReplicatedInventory>();
        for (int32 value = 0; value < (end == End::Block ? 900 : 1); ++value) {
            REQUIRE(bed.server.Get(fresh).order.TryPushBack(value));
        }

        const NetObjectId id =
            bed.Register(fresh.Handle(), {.owner = 0, .filter = NetObjectFilter::OwnerOnly});
        Show(bed, bed.Server(object), fresh.Handle());
        bed.Pass();
        TestPacket packet;
        bed.Write(packet, 0, FullPacket);
        CHECK((packet.bytes == 0) == (end == End::Block));
        CHECK(bed.HeardCount(object) == 0);
        switch (end) {
        case End::Unregister:
            bed.server.replication.Unregister(id);
            break;
        case End::LeaveScope:
            CHECK(bed.server.replication.SetOwner(id, 0));
            break;
        case End::Stop:
            bed.server.replication.StopReplication(id, bed.server.context);
            break;
        case End::Block: {
            TestMessages messages(types.allocator);
            messages.failure = ErrorCode::InvalidArgument;
            CHECK(bed.server.replication.SendLargeRecords(bed.Connection(), messages,
                                                          bed.server.context) == 0);
            break;
        }
        }

        // 생성의 결말을 모르는 채로도 나간다.
        bed.Pass();
        TestPacket call;
        bed.Write(call, 0, FullPacket);
        CHECK(bed.Read(call) == ErrorCode::None);
        CHECK((bed.HeardCount(object) == 1 && bed.On(object)->target.IsNull()));
        CHECK(bed.Got(StatRpcUnresolvedArg) == 1);
        if (packet.bytes != 0) {
            bed.Resolve(packet, false);
        }

        bed.Resolve(call, true);
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
    }
}

// 이 연결의 범위에 없는 객체는 처음부터 기다리지 않는다. 다른 연결은 그대로 기다린다.
TEST(NetRpcTarget_EachConnectionWaitsForItsOwn) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 2});
    const auto object = bed.Add();
    const auto fresh = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .sync = false});
    Show(bed, bed.Server(object), fresh.root.Handle());
    bed.Pass();
    TestPacket first;
    TestPacket second;
    bed.Write(first, 0);
    bed.Write(second, 1);
    CHECK((bed.Read(first, 0) == ErrorCode::None && bed.Read(second, 1) == ErrorCode::None));
    CHECK((bed.HeardCount(object, 0) == 0 && bed.HeardCount(object, 1) == 1));
    CHECK(bed.On(object, 1)->target.IsNull());
    bed.Resolve(first, true, 0);
    bed.Resolve(second, true, 1);
    bed.Drain(0);
    CHECK((bed.HeardCount(object, 0) == 1 && Shown(bed, object, fresh.id)));
}

// 멈춘 객체는 받는 쪽에 있다. 기다리지 않고 그대로 풀린다.
TEST(NetRpcTarget_PausedObjectsAreKnown) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto kept = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = true});
    CHECK(bed.server.replication.SetOwner(kept.id, 0));
    (void)bed.Sync();
    Show(bed, bed.Server(object), kept.root.Handle());
    (void)bed.Sync();
    CHECK((bed.HeardCount(object) == 1 && Shown(bed, object, kept.id)));
}

// 기다림이 상한의 절반을 채우면 풀고 알린다. 정상 연결이 닫히지 않는다.
TEST(NetRpcTarget_HalfTheLimitEndsTheWait) {
    ReplicationTypes types;
    for (const bool bytes : {false, true}) {
        LogCounter logs(types.allocator);
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const auto fresh = bed.Add({.sync = false});
        bed.Pass();
        TestPacket creation;
        bed.Write(creation);
        Show(bed, bed.Server(object), fresh.root.Handle());
        const usize half =
            bytes ? NetRpcOutbox::MaxStreamBytes / 2 / 900 : NetRpcOutbox::MaxStreamCalls / 2 - 2;
        Array<uint8> load(types.allocator);
        CHECK(load.TryResize(900));
        const auto call = [&]() noexcept {
            if (bytes) {
                bed.Server(object).SendLoad(load);
            } else {
                bed.Server(object).SendTell(1);
            }

            CHECK(bed.last.drop == NetRpcDrop::None);
        };
        for (usize at = 0; at < half; ++at) {
            call();
        }

        bed.Pass();
        TestPacket none;
        bed.Write(none, 0, FullPacket);
        CHECK((none.bytes == 0 && logs.warnings == 0));
        call();
        // 부른 때가 아니라 판정 뒤에 푼다. 생성의 결말을 모르는데도 나간다. 크기는 절반을
        // 넘었으므로 그것도 알린다.
        const uint32 told = bytes ? 1 : 0;
        CHECK(logs.warnings == told);
        bed.Pass();
        CHECK(logs.warnings == told + 1);
        TestPacket calls;
        bed.Write(calls, 0, FullPacket);
        CHECK(calls.bytes != 0);
        CHECK(bed.Read(calls) == ErrorCode::None);
        CHECK((bed.HeardCount(object) != 0 && bed.On(object)->target.IsNull()));
        bed.Resolve(creation, false);
        bed.Resolve(calls, true);
        bed.Drain(0, FullPacket);
        CHECK(bed.HeardCount(object) == half + 2);
        CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);
    }
}

// 막힌 연결에서 인자를 기다릴 때마다 경고하지 않는다. 알리지 않은 것은 1초 뒤에 센 수로 알린다.
TEST(NetRpcTarget_EndedWaitsAreToldOnceASecond) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto fresh = bed.Add({.sync = false});
    bed.Pass();
    TestPacket creation;
    bed.Write(creation);
    for (usize at = 0; at < NetRpcOutbox::MaxStreamCalls / 2; ++at) {
        Show(bed, bed.Server(object), fresh.root.Handle());
    }

    CHECK(logs.warnings == 0);
    bed.Pass();
    CHECK(logs.warnings == 1);
    Show(bed, bed.Server(object), fresh.root.Handle());
    CHECK(logs.warnings == 2); // 절반을 넘었다는 다른 경고다
    for (uint32 pass = 0; pass < 5; ++pass) {
        Show(bed, bed.Server(object), fresh.root.Handle());
        bed.Pass();
    }

    CHECK(logs.warnings == 2);
    bed.now += 1'000 * RpcEventBed::MsNs - 1;
    bed.Pass();
    CHECK(logs.warnings == 2);
    ++bed.now;
    bed.Pass();
    CHECK(logs.warnings == 3);
    bed.now += 1'500 * RpcEventBed::MsNs;
    bed.Pass();
    CHECK((logs.warnings == 3 && logs.errors == 0));
    bed.Resolve(creation, false);
    bed.Drain();
    CHECK(bed.HeardCount(object) == NetRpcOutbox::MaxStreamCalls / 2 + 6);
}

// 기다리는 동안 부른 객체가 범위를 나가거나 멈추거나 끝난다. 기다림이 남지 않는다.
TEST(NetRpcTarget_TheCallerMayLeaveFirst) {
    ReplicationTypes types;
    for (const bool keep : {false, true}) {
        RpcEventBed bed(types);
        const auto object =
            bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = keep});
        const auto fresh = bed.Add({.sync = false});
        Show(bed, bed.Server(object), fresh.root.Handle());
        bed.Server(object).SendTell(1);
        bed.Pass();
        CHECK(bed.server.replication.SetOwner(object.id, 0));
        CHECK(bed.SendDrops(NetRpcDrop::OutOfScope) == 2);
        (void)bed.Sync();
        CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
        (void)bed.Sync();
        bed.Server(object).SendTell(5);
        bed.Drain();
        CHECK(bed.Heard(object, 5, 1));
    }
}

// 가리키는 객체가 메시지로 가는 큰 것이다. 메시지가 처리된 뒤에 간다.
TEST(NetRpcTarget_WaitsForALargeCreation) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    auto fresh = bed.server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(bed.server.Get(fresh).order.TryPushBack(value));
    }

    const NetObjectId id = bed.Register(fresh.Handle(), {});
    Show(bed, bed.Server(object), fresh.Handle());
    bed.Pass();
    TestPacket packet;
    bed.Write(packet, 0, FullPacket);
    TestMessages messages(types.allocator);
    CHECK(bed.server.replication.SendLargeRecords(bed.Connection(), messages, bed.server.context) ==
          1);
    bed.Pass();
    bed.Write(packet, 0, FullPacket);
    CHECK((packet.bytes == 0 && bed.HeardCount(object) == 0));
    CHECK(messages.DeliverNext(bed.server, bed.Client(), bed.Connection()));
    bed.Drain();
    CHECK((bed.HeardCount(object) == 1 && Shown(bed, object, id)));
}

// 아무 객체나 만들고 없애며 서로를 가리킨다. 손실 속에서도 살아 있는 것을 가리킨 RPC는 null이 되지
// 않고, 순서가 지켜지고, 끝에 남는 것이 없다.
TEST(NetRpcTarget_RandomTargetsResolve) {
    ReplicationTypes types;
    for (uint32 seed = 1; seed <= 8; ++seed) {
        RandomStream random(seed * 15'485'863);
        RpcEventBed bed(types);
        const auto object = bed.Add();
        struct Seen {
            uint32 calls = 0;
            uint32 missing = 0;
        } seen;
        RpcEvents* mine = bed.On(object);
        REQUIRE(mine != nullptr);
        mine->hookUser = &seen;
        mine->hook = [](RpcEvents& events, int32, void* user) noexcept {
            auto& counts = *static_cast<Seen*>(user);
            ++counts.calls;
            counts.missing += events.target.IsNull() ? 1 : 0;
        };
        Array<RpcEventBed::Object> others(types.allocator);
        struct Flying {
            TestPacket packet;
            bool read = false;
        };
        Array<UniquePtr<Flying>> flying(types.allocator);
        uint32 called = 0;
        for (uint32 round = 0; round < 700; ++round) {
            const bool busy = round < 500;
            if (busy && others.Size() < 60 && random.NextUInt32Below(4) == 0) {
                CHECK(others.TryPushBack(bed.Add({.sync = false})));
                Show(bed, bed.Server(object), others.Last().root.Handle());
                ++called;
            } else if (busy && !others.IsEmpty() && random.NextUInt32Below(3) == 0) {
                const uint32 at = random.NextUInt32Below(static_cast<uint32>(others.Size()));
                Show(bed, bed.Server(object), others[at].root.Handle());
                ++called;
            }

            bed.Pass();
            auto made = UniquePtr<Flying>::TryMake(types.allocator);
            REQUIRE(made);
            bed.Write(made.Value()->packet, 0, 60 + random.NextUInt32Below(80));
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
                bed.Resolve(flying[at]->packet, flying[at]->read);
                CHECK(flying.TryRemoveAt(at));
            }

            CHECK(bed.IsBalanced());
        }

        CHECK((bed.Rpcs().PendingCalls(bed.Connection()) == 0 && called > 100));
        CHECK((seen.calls == called && seen.missing == 0));
        CHECK(bed.Got(StatRpcUnresolvedArg) == 0);
    }
}

} // namespace net_rpc_event_target_tests_file
} // namespace rocks::net::test
