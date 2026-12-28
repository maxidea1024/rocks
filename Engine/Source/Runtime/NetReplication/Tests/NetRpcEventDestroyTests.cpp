#include "NetRpcEventTestSupport.h"

#include "../Private/NetRpcWire.h"
#include "../Private/NetStateWire.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetPacketWriter.h>
#include <TestSupport/NFailAllocator.h>

// 없어지는 객체의 마지막 신뢰 RPC다(Docs/Design/GameNetworking 8.15절의 "파괴와 함께"). 파괴
// 레코드에 실려 가고, 받는 쪽은 그것이 돈 뒤에 객체를 없앤다.
namespace rocks::net::test {
namespace net_rpc_event_destroy_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

// 객체가 없어진 뒤에도 무엇이 돌았는지 본다.
struct Recorder {
    explicit Recorder(ReplicationTypes& types) noexcept : heard(types.allocator) {
    }

    void Listen(RpcEvents* events) noexcept {
        REQUIRE(events != nullptr);
        events->hook = [](RpcEvents& self, int32 value, void* user) noexcept {
            auto& recorder = *static_cast<Recorder*>(user);
            CHECK(recorder.heard.TryPushBack(value));
            recorder.target = self.target;
        };
        events->hookUser = this;
    }

    // first부터 차례로 count개만 돌았다.
    bool Is(int32 first, int32 count) const noexcept {
        bool same = heard.Size() == static_cast<usize>(count);
        for (int32 at = 0; same && at < count; ++at) {
            same = heard[static_cast<usize>(at)] == first + at;
        }

        return same;
    }

    Array<int32> heard;
    ObjectHandle target{};
};

void Show(RpcEventBed& bed, const RpcEventBed::Object& object, ObjectHandle other) noexcept {
    const SoftObjectRef<> none(NetAllocator());
    bed.Server(object).SendShow(WeakObjectRef<Object>(other), Name(), {}, none);
}

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    return bytes;
}

TEST(NetRpcDestroy_TheLastCallsArrive) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 2});
    const auto object = bed.Add();
    Recorder first(types);
    Recorder second(types);
    first.Listen(bed.On(object, 0));
    second.Listen(bed.On(object, 1));
    bed.Server(object).SendTell(1);
    bed.Server(object).SendFlash(9);
    bed.Server(object).SendTell(2);
    bed.server.replication.Unregister(object.id);
    CHECK(bed.SendDrops(NetRpcDrop::WithObject) == 2); // 비신뢰 RPC다
    bed.Server(object).SendTell(3);
    CHECK(bed.last.drop == NetRpcDrop::NotRegistered);
    CHECK(bed.Sync() == 2);
    for (uint32 at = 0; at < 2; ++at) {
        CHECK((at == 0 ? first : second).Is(1, 2));
        CHECK((bed.On(object, at) == nullptr && bed.Client(at).host.destroyed == 1));
        CHECK(bed.Client(at).host.lastReason == NetDestroyReason::Destroyed);
        CHECK(bed.Client(at).replication.ObjectCount() == 0);
        CHECK(bed.Rpcs().PendingCalls(bed.Connection(at)) == 0);
    }

    CHECK((bed.Sent(StatRpcConfirmed) == 4 && bed.Sent(StatRpcResent) == 0));
}

// 파괴 레코드를 잃거나, 받았는데 확인을 잃는다.
TEST(NetRpcDestroy_LossesDoNotLoseOrRepeatThem) {
    ReplicationTypes types;
    for (const bool read : {false, true}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const auto other = bed.Add();
        Recorder recorder(types);
        recorder.Listen(bed.On(object));
        bed.Server(object).SendTell(1);
        bed.Server(object).SendTell(2);
        bed.server.replication.Unregister(object.id);
        bed.Pass();
        TestPacket lost;
        bed.Write(lost);
        if (read) {
            CHECK(bed.Read(lost) == ErrorCode::None);
        }

        bed.Resolve(lost, false);
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 2);
        (void)bed.Sync();
        CHECK((recorder.Is(1, 2) && bed.Client().host.destroyed == 1));
        CHECK((bed.Sent(StatRpcConfirmed) == 2 && bed.Sent(StatRpcResent) == 2));
        // 두 번째 것은 이미 없는 객체의 것이다.
        CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == (read ? 2 : 0));
        // 다른 객체에는 아무 일도 없다.
        bed.Server(other).SendTell(5);
        (void)bed.Sync();
        CHECK(bed.Heard(other, 5, 1));
    }
}

// 파괴를 두 번 받은 번호를 새 객체가 쓴다. 새 객체의 순번은 처음부터다.
TEST(NetRpcDestroy_TheNextObjectStartsFresh) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.server = {.maxObjects = 2}});
    const auto object = bed.Add();
    Recorder recorder(types);
    recorder.Listen(bed.On(object));
    bed.Server(object).SendTell(1);
    bed.server.replication.Unregister(object.id);
    bed.Pass();
    TestPacket copies[2];
    bed.Write(copies[0]);
    CHECK((bed.Read(copies[0]) == ErrorCode::None && recorder.Is(1, 1)));
    bed.Resolve(copies[0], false);
    bed.Pass();
    bed.Write(copies[1]);
    CHECK((bed.Read(copies[1]) == ErrorCode::None && recorder.Is(1, 1)));
    bed.Resolve(copies[1], true);
    const auto next = bed.Add();
    CHECK((next.id.Index() == object.id.Index() && next.id != object.id));
    bed.Server(next).SendTell(2);
    (void)bed.Sync();
    CHECK((bed.Heard(next, 2, 1) && recorder.Is(1, 1)));
}

// 앞의 레코드가 나른 것이 도착했는지 모르는 채로 없앤다. 파괴 레코드가 다시 싣고 한 번만 돈다.
TEST(NetRpcDestroy_CallsInFlightAreRepeated) {
    ReplicationTypes types;
    for (const uint32 arrived : {0u, 1u, 2u, 3u}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Recorder recorder(types);
        recorder.Listen(bed.On(object));
        TestPacket flying[2];
        for (int32 at = 0; at < 2; ++at) {
            bed.Server(object).SendTell(at);
            bed.Pass();
            bed.Write(flying[at]);
        }

        bed.Server(object).SendTell(2);
        bed.server.replication.Unregister(object.id);
        // 하나만 먼저 확정된다.
        const bool first = (arrived & 1) != 0;
        const bool second = (arrived & 2) != 0;
        if (first) {
            CHECK(bed.Read(flying[0]) == ErrorCode::None);
        }

        if (second) {
            CHECK(bed.Read(flying[1]) == ErrorCode::None);
        }

        bed.Resolve(flying[0], first);
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == (first ? 2 : 3));
        bed.Pass();
        TestPacket destroy;
        bed.Write(destroy);
        // 레코드를 쓴 뒤에 확정돼도 된다.
        bed.Resolve(flying[1], second);
        CHECK(bed.Read(destroy) == ErrorCode::None);
        bed.Resolve(destroy, true);
        CHECK((recorder.Is(0, 3) && bed.Client().host.destroyed == 1));
        CHECK((bed.Sent(StatRpcConfirmed) == 3 && bed.Rpcs().PendingCalls(bed.Connection()) == 0));
    }
}

// 없앤 객체의 묶음도 확정될 때까지 연결의 상한에 든다. 한꺼번에 많이 없애면 접속이 닫힌다. 도착한
// 만큼 다시 부를 수 있다.
TEST(NetRpcDestroy_LastWordsShareTheLimit) {
    ReplicationTypes types;
    for (const bool delivers : {true, false}) {
        LogCounter logs(types.allocator);
        RpcEventBed bed(types, {.settings = {.maxPendingBytes = 8 * 1024}});
        Array<RpcEventBed::Object> objects(types.allocator);
        for (uint32 at = 0; at < 12; ++at) {
            CHECK(objects.TryPushBack(bed.Add()));
        }

        Array<uint8> bytes(types.allocator);
        CHECK(bytes.TryResize(1'000));
        const auto failure = [&]() noexcept { return bed.Rpcs().FailureOf(bed.Connection()); };
        uint32 ended = 0;
        for (; ended < 12 && failure() == NetRpcOutboxFailure::None; ++ended) {
            bed.Server(objects[ended]).SendLoad(bytes);
            bed.server.replication.Unregister(objects[ended].id);
            if (delivers) {
                (void)bed.Sync(FullPacket);
            }
        }

        CHECK(failure() == (delivers ? NetRpcOutboxFailure::None : NetRpcOutboxFailure::Overflow));
        CHECK(ended == (delivers ? 12 : 9));
        CHECK(bed.Got(StatRpcExecuted) == (delivers ? 12 : 0));
    }
}

// 비워 둔 순번이 앞에 있어도 뒤의 것이 돈다.
TEST(NetRpcDestroy_EmptySequencesAreCarried) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    auto part = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
    (void)bed.Sync();
    Recorder recorder(types);
    recorder.Listen(bed.On(object));
    bed.server.Get(part).SendTell(7);
    bed.Pass();
    TestPacket lost;
    bed.Write(lost);
    bed.server.Get(part).SendTell(8);
    bed.Server(object).SendTell(1);
    CHECK(bed.server.replication.RemoveSubobject(part.Handle()));
    bed.Resolve(lost, false);
    bed.Pass(); // 부분이 없어진 것은 송신 단계가 가린다
    bed.server.replication.Unregister(object.id);
    (void)bed.Sync();
    CHECK((recorder.Is(1, 1) && bed.SendDrops(NetRpcDrop::PartGone) == 2));
    CHECK((bed.Got(StatRpcEmpty) == 2 && bed.Client().host.destroyed == 1));
}

// 한 레코드에 들어가는 만큼만 간다. 나머지는 세고 알린다.
TEST(NetRpcDestroy_OnlyOneRecordCarriesThem) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Recorder recorder(types);
        recorder.Listen(bed.On(object));
        for (int32 value = 0; value < 40; ++value) {
            bed.Server(object).SendTell(value);
        }

        const uint32 before = logs.warnings;
        bed.server.replication.Unregister(object.id);
        CHECK((bed.SendDrops(NetRpcDrop::WithObject) == 8 && logs.warnings == before + 1));
        (void)bed.Sync(FullPacket);
        CHECK(
            (recorder.Is(0, static_cast<int32>(NetRpcWindow)) && bed.Client().host.destroyed == 1));
    }

    // 크기의 상한이다. 레코드에 들어가는 가장 큰 것 하나는 언제나 간다.
    RpcEventBed bed(types, {.settings = {.maxLargeBytes = 0}});
    const auto object = bed.Add();
    Recorder recorder(types);
    recorder.Listen(bed.On(object));
    int32 largest = 0;
    for (int32 size = 1'100; size > 900 && largest == 0; --size) {
        bed.Server(object).SendLoad(BytesOf(types.allocator, static_cast<usize>(size)));
        largest = bed.last.drop == NetRpcDrop::None ? size : 0;
    }

    REQUIRE(largest != 0);
    bed.Server(object).SendTell(1);
    bed.server.replication.Unregister(object.id);
    CHECK(bed.SendDrops(NetRpcDrop::WithObject) == 1);
    // 다른 레코드가 많아도 언젠가 들어간다.
    for (uint32 at = 0; at < 8; ++at) {
        (void)bed.Add({.sync = false});
    }

    for (uint32 pass = 0; pass < 4 && bed.Client().host.destroyed == 0; ++pass) {
        (void)bed.Sync(FullPacket);
    }

    CHECK((recorder.Is(largest, 1) && bed.Client().host.destroyed == 1));
}

// 한 수신 단계에 온 것이다. 만들기, RPC, 파괴를 언제 읽었는지에 따라 달라지지 않는다.
TEST(NetRpcDestroy_ObjectsStartBeforeTheyEnd) {
    ReplicationTypes types;
    for (const bool starts : {true, false}) {
        RpcEventBed bed(types);
        bed.Client().host.playing = false;
        const auto object = bed.Add({.sync = false});
        bed.Pass();
        bed.Server(object).SendTell(1);
        (void)bed.Sync();
        bed.Server(object).SendTell(2);
        bed.server.replication.Unregister(object.id);
        (void)bed.Sync();
        // 없앨 때까지는 있지만 서버로 보내는 일에는 이미 없다.
        CHECK((!bed.Client().replication.Find(object.id).IsNull() &&
               !bed.Client().replication.StreamOf(object.id)));
        CHECK((bed.Client().host.spawned == 1 && bed.Client().host.destroyed == 0));
        CHECK(bed.Client().replication.WaitingRpcCount() == 2);
        // 시작하기 전이면 그대로 기다린다.
        (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
        CHECK(bed.Client().host.destroyed == 0);
        bed.Client().host.playing = starts;
        bed.Started();
        CHECK((bed.Client().host.destroyed == 1 && bed.Client().replication.ObjectCount() == 0));
        CHECK(bed.Got(StatRpcExecuted) == (starts ? 2 : 0));
        CHECK(bed.ReceiveDrops(NetRpcDrop::NotStarted) == (starts ? 0 : 2));
    }
}

// 만드는 레코드를 잃었다. 서버가 없앤 뒤이므로 다시 만들지 않는다.
TEST(NetRpcDestroy_LostCreationsLoseTheCalls) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    bed.Pass();
    bed.Server(object).SendTell(1);
    TestPacket creation;
    bed.Write(creation);
    REQUIRE(creation.bytes != 0);
    bed.server.replication.Unregister(object.id);
    bed.Pass();
    TestPacket destroy;
    bed.Write(destroy);
    CHECK(bed.Read(destroy) == ErrorCode::None);
    bed.Resolve(creation, false);
    bed.Resolve(destroy, true);
    CHECK((bed.Client().host.spawned == 0 && bed.ReceiveDrops(NetRpcDrop::NoObject) == 1));
    CHECK((bed.Got(StatRpcReceived) == 1 && bed.Rpcs().PendingCalls(bed.Connection()) == 0));
}

// 아무 연결에도 보낸 적이 없는 객체다. 이때는 만들기가 가지 않으므로 받을 곳이 없다.
TEST(NetRpcDestroy_UnknownObjectsLeaveNothing) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    bed.Pass();
    bed.Server(object).SendTell(1);
    CHECK(bed.last.drop == NetRpcDrop::None);
    bed.server.replication.Unregister(object.id);
    CHECK((bed.SendDrops(NetRpcDrop::WithObject) == 1 && bed.IsBalanced()));
    CHECK(bed.Sync() == 0);
    CHECK(bed.Client().host.spawned == 0);
}

// 마지막 RPC가 자기를 가리킨다. 서버가 없앤 뒤에 부른 것에는 null로 간다.
TEST(NetRpcDestroy_LastCallsMayNameTheirObject) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto other = bed.Add();
    Recorder recorder(types);
    recorder.Listen(bed.On(object));
    const ObjectHandle mine = bed.Client().replication.Find(object.id);
    Show(bed, object, object.root.Handle());
    bed.server.replication.Unregister(object.id);
    bed.Client().host.playing = false;
    (void)bed.Sync();
    CHECK((bed.Client().replication.FindLive(mine).IsNull() && recorder.heard.IsEmpty()));
    bed.Client().host.playing = true;
    Show(bed, other, object.root.Handle());
    bed.Started();
    CHECK((recorder.heard.Size() == 1 && recorder.target == mine));
    CHECK(bed.Client().host.destroyed == 1);
    (void)bed.Sync();
    CHECK((bed.HeardCount(other) == 1 && bed.On(other)->target.IsNull()));
}

// 범위에서 나갔다가 시작 전에 돌아온다. 같은 객체로 이어지고 앞의 것도 그 객체에서 돈다.
TEST(NetRpcDestroy_ReturningObjectsAreKept) {
    ReplicationTypes types;
    for (const bool returns : {true, false}) {
        RpcEventBed bed(types);
        const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly});
        Recorder recorder(types);
        recorder.Listen(bed.On(object));
        const RpcEvents* mine = bed.On(object);
        bed.Client().host.playing = false;
        bed.Server(object).SendTell(1);
        (void)bed.Sync();
        CHECK(bed.server.replication.SetOwner(object.id, 0));
        (void)bed.Sync();
        CHECK((bed.Client().host.destroyed == 0 && !bed.Client().replication.StreamOf(object.id)));
        if (returns) {
            CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
            bed.Pass();
            bed.Server(object).SendTell(2);
            (void)bed.Sync();
            CHECK(bed.Client().replication.StreamOf(object.id));
        }

        bed.Client().host.playing = true;
        bed.Started();
        CHECK(recorder.Is(1, returns ? 2 : 1));
        CHECK(bed.Client().host.destroyed == (returns ? 0 : 1));
        CHECK((bed.On(object) == (returns ? mine : nullptr)));
        CHECK((returns || bed.Client().host.lastReason == NetDestroyReason::OutOfScope));
    }
}

// 시작 처리가 오지 않는 사이에 서버가 번호를 다시 쓴다. 앞의 객체는 그때 없앤다.
TEST(NetRpcDestroy_ReusedNumbersEndTheWait) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.server = {.maxObjects = 2}});
    const auto object = bed.Add();
    Recorder recorder(types);
    recorder.Listen(bed.On(object));
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(1);
    bed.server.replication.Unregister(object.id);
    (void)bed.Sync();
    CHECK(bed.Client().host.destroyed == 0);
    const auto next = bed.Add();
    REQUIRE((next.id.Index() == object.id.Index() && bed.On(next) != nullptr));
    CHECK((bed.Client().host.destroyed == 1 && recorder.heard.IsEmpty()));
    CHECK(bed.ReceiveDrops(NetRpcDrop::NotStarted) == 1);
    bed.Server(next).SendTell(2);
    (void)bed.Sync();
    bed.Client().host.playing = true;
    bed.Started();
    CHECK((bed.Heard(next, 2, 1) && bed.Client().replication.ObjectCount() == 1));
}

// 이미 없애기로 한 객체의 번호로 또 파괴가 온다. 그사이 서버가 만들고 없앤 다른 객체의 것이다.
TEST(NetRpcDestroy_AnotherObjectMayEndUnseen) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.server = {.maxObjects = 2}});
    const auto object = bed.Add();
    Recorder recorder(types);
    recorder.Listen(bed.On(object));
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(1);
    bed.server.replication.Unregister(object.id);
    (void)bed.Sync();
    const auto unseen = bed.Add({.sync = false});
    CHECK(unseen.id.Index() == object.id.Index());
    bed.Pass();
    bed.Server(unseen).SendTell(9);
    TestPacket creation;
    bed.Write(creation);
    bed.server.replication.Unregister(unseen.id);
    bed.Pass();
    TestPacket destroy;
    bed.Write(destroy);
    CHECK(bed.Read(destroy) == ErrorCode::None);
    bed.Resolve(creation, false);
    bed.Resolve(destroy, true);
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 1 && bed.Client().host.destroyed == 0));
    bed.Client().host.playing = true;
    bed.Started();
    CHECK((recorder.Is(1, 1) && bed.Client().host.destroyed == 1));
}

// 떼어 낸 객체는 이쪽에 남는다. 번호를 급히 비워도 받은 RPC는 그 객체에서 돈다.
TEST(NetRpcDestroy_ReleasedObjectsStillHear) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.server = {.maxObjects = 2}});
    const auto object = bed.Add();
    Recorder recorder(types);
    recorder.Listen(bed.On(object));
    const ObjectHandle mine = bed.Client().replication.Find(object.id);
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(1);
    Show(bed, object, object.root.Handle());
    (void)bed.Sync();
    bed.server.replication.StopReplication(object.id, bed.server.context);
    (void)bed.Sync();
    CHECK(bed.Client().host.detached == 0);
    const auto next = bed.Add();
    REQUIRE((next.id.Index() == object.id.Index() && bed.On(next) != nullptr));
    CHECK((bed.Client().host.detached == 1 && recorder.heard.IsEmpty()));
    CHECK(bed.Client().replication.WaitingRpcCount() == 2);
    bed.Server(next).SendTell(5);
    (void)bed.Sync();
    CHECK(bed.Client().replication.WaitingRpcCount() == 3);
    bed.Client().host.playing = true;
    bed.Started();
    REQUIRE(recorder.heard.Size() == 2);
    CHECK((recorder.heard[0] == 1 && recorder.heard[1] == 0 && recorder.target == mine));
    CHECK((bed.Heard(next, 5, 1) && bed.Client().replication.WaitingRpcCount() == 0));

    // 게임이 그 객체를 없앴으면 버린다.
    bed.Client().host.playing = false;
    bed.Server(next).SendTell(6);
    (void)bed.Sync();
    const ObjectHandle second = bed.Client().replication.Find(next.id);
    bed.server.replication.StopReplication(next.id, bed.server.context);
    (void)bed.Sync();
    const auto last = bed.Add();
    REQUIRE(bed.On(last) != nullptr);
    bed.Client().host.Lose(second);
    bed.Client().host.playing = true;
    bed.Started();
    CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == 1);
    CHECK(bed.Client().replication.WaitingRpcCount() == 0);
}

// 비우면 까닭이 하나다.
TEST(NetRpcDestroy_ClearingEndsTheWait) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(1);
    bed.server.replication.Unregister(object.id);
    (void)bed.Sync();
    bed.Client().replication.Clear(bed.Client().context);
    CHECK((bed.Client().host.destroyed == 1 &&
           bed.Client().host.lastReason == NetDestroyReason::Destroyed));
    CHECK(bed.ReceiveDrops(NetRpcDrop::Disconnected) == 1);
    CHECK((bed.Client().replication.ObjectCount() == 0 && bed.IsBalanced()));
}

// 등록을 풀거나 복제를 끊을 때 쥐고 있던 것을 먼저 내보낸다. 더 기다리지 않는다.
TEST(NetRpcDestroy_HeldCallsLeaveFirst) {
    ReplicationTypes types;
    for (const bool stops : {true, false}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Recorder recorder(types);
        recorder.Listen(bed.On(object));
        const auto argument = bed.server.Make<RpcEvents>();
        bed.Expect(argument.Handle(), argument.Handle());
        Show(bed, object, argument.Handle());
        CHECK(bed.last.held);
        bed.Server(object).SendTell(1);
        CHECK((bed.last.held && bed.Rpcs().HeldCalls() == 2));
        if (stops) {
            bed.server.replication.StopReplication(object.id, bed.server.context);
        } else {
            bed.server.replication.Unregister(object.id);
        }

        CHECK((bed.Rpcs().HeldCalls() == 0 && bed.lastHeld.drop == NetRpcDrop::None));
        CHECK(bed.Sent(StatRpcUnresolvedArg) == 1);
        bed.Drain();
        (void)bed.Sync();
        CHECK((recorder.Is(0, 2) && recorder.target.IsNull()));
        CHECK(bed.Client().host.detached == (stops ? 1 : 0));
        CHECK(bed.Client().host.destroyed == (stops ? 0 : 1));
        bed.Forget(argument.Handle());
    }
}

// 할당마다 실패시킨다. 파괴 레코드를 다시 받으면 하나도 잃지 않는다.
TEST(NetRpcDestroy_ReadingRetriesWithoutMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    uint32 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 200; ++attempt) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Recorder recorder(types);
        recorder.Listen(bed.On(object));
        bed.Server(object).SendLoad(BytesOf(types.allocator, 60));
        bed.Server(object).SendLoad(BytesOf(types.allocator, 61));
        bed.server.replication.Unregister(object.id);
        bed.Pass();
        TestPacket packet;
        bed.Write(packet);
        failing.FailOnAttempt(attempt);
        const ErrorCode outcome = bed.Read(packet);
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK((outcome == ErrorCode::None || outcome == ErrorCode::OutOfMemory));
        failures += finished ? 0 : 1;
        bed.Resolve(packet, outcome == ErrorCode::None);
        CHECK(bed.IsBalanced());
        (void)bed.Sync();
        (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
        bed.Started();
        CHECK((recorder.Is(60, 2) && bed.Client().host.destroyed == 1));
        CHECK(bed.Sent(StatRpcConfirmed) == 2);
    }

    CHECK((finished && failures >= 3));
}

// 손으로 쓴 파괴 레코드를 읽힌다.
template <class Rest>
ErrorCode ForgeDestroy(RpcEventBed& bed, NetObjectId id, NetRecordEnd end, Rest&& rest) noexcept {
    uint8 body[1200]{};
    NetPacketWriter packet(Span<uint8>(body), 16);
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
    WriteStateHeader(bits, {.revision = bed.Client().replication.LastRevision() + 1,
                            .serverTick = 9,
                            .indexBits = bed.Client().replication.IndexBits()});
    bits.WriteBits(static_cast<uint8>(NetRecordKind::Destroy), NetRecordKindBits);
    bits.WriteBits(id.Index(), bed.Client().replication.IndexBits());
    bits.WriteBits(static_cast<uint8>(end), NetRecordEndBits);
    rest(bits);
    CHECK(packet.EndFrame());
    return ReadPacket(bed.Client(), packet.Body());
}

TEST(NetRpcDestroy_WrongRecordsAreRejected) {
    ReplicationTypes types;
    const auto empty = [](NetBitWriter& bits) noexcept {
        bits.WriteBool(true);
        bits.WriteBits(0, NetRpcStreamBits);
        WriteRecordRpc(bits, {.reliable = true, .live = false});
        bits.WriteBool(false);
    };
    for (const NetRecordEnd end :
         {NetRecordEnd::Destroyed, NetRecordEnd::OutOfScope, NetRecordEnd::Detached}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const ErrorCode error = ForgeDestroy(bed, object.id, end, empty);
        CHECK(error == (end == NetRecordEnd::Destroyed ? ErrorCode::None : ErrorCode::CorruptData));
        CHECK(bed.Got(StatRpcReceived) == (error == ErrorCode::None ? 1 : 0));
    }

    // 모르는 객체의 것도 끝까지 읽는다.
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const NetObjectId unknown(object.id.Index() + 1, 0);
    CHECK(ForgeDestroy(bed, unknown, NetRecordEnd::Destroyed, [](NetBitWriter& bits) noexcept {
              bits.WriteBool(true);
              bits.WriteBits(3, NetRpcStreamBits);
              WriteRecordRpc(bits, {.reliable = true, .number = 200, .length = 11});
              bits.WriteBits(5, 11);
              WriteRecordRpc(bits, {.reliable = true, .live = false, .sequence = 1});
              bits.WriteBool(false);
          }) == ErrorCode::None);
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 1 && bed.IsBalanced()));
    CHECK(ForgeDestroy(bed, unknown, NetRecordEnd::Destroyed, [](NetBitWriter& bits) noexcept {
              bits.WriteBool(true);
              bits.WriteBits(3, NetRpcStreamBits);
              WriteRecordRpc(bits, {.reliable = true, .number = 200, .length = 9'000});
          }) == ErrorCode::CorruptData);
}

} // namespace net_rpc_event_destroy_tests_file
} // namespace rocks::net::test
