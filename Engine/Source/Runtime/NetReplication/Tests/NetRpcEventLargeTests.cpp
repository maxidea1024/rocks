#include "../Private/NetRpcWire.h"
#include "NetRpcEventTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Text/String.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetTransport/NetPacketWriter.h>
#include <TestSupport/NFailAllocator.h>

// 서버가 보내는 큰 인자다. 레코드가 아니라 제어 흐름의 메시지로 간다(Docs/Design/GameNetworking
// 8.17절).
namespace rocks::net::test {
namespace net_rpc_event_large_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    for (usize at = 0; at < count; ++at) {
        bytes[at] = static_cast<uint8>(at * 7);
    }

    return bytes;
}

bool HasBytes(const RpcEvents& events, usize count) noexcept {
    bool same = !events.failed && events.blob.Size() == count;
    for (usize at = 0; same && at < count; ++at) {
        same = events.blob[at] == static_cast<uint8>(at * 7);
    }

    return same;
}

template <usize Count>
bool IsLog(const Array<int32>& log, const int32 (&expected)[Count]) noexcept {
    bool same = log.Size() == Count;
    for (usize at = 0; same && at < Count; ++at) {
        same = log[at] == expected[at];
    }

    return same;
}

// 객체가 없어진 뒤에도 남는 기록이다.
struct Recorder {
    explicit Recorder(Allocator& allocator) noexcept : heard(allocator) {
    }

    void Listen(RpcEvents* events) noexcept {
        REQUIRE(events != nullptr);
        events->hook = [](RpcEvents&, int32 value, void* user) noexcept {
            CHECK(static_cast<Recorder*>(user)->heard.TryPushBack(value));
        };
        events->hookUser = this;
    }

    Array<int32> heard;
};

// 연결 하나의 메시지를 나른다.
struct Courier {
    Courier(RpcEventBed& target, Allocator& allocator, uint32 client = 0) noexcept
        : bed(&target), at(client), messages(allocator) {
        messages.schemas = &bed->server;
    }

    void Send() noexcept {
        bed->Rpcs().SendMessages(bed->Connection(at), messages);
    }

    bool Deliver() noexcept {
        return messages.DeliverNext(bed->server, bed->Client(at), bed->Connection(at));
    }

    ErrorCode Read(Span<const uint8> message) noexcept {
        const auto read = bed->Client(at).replication.ReadMessage(message, bed->Client(at).context);
        return read ? ErrorCode::None : read.Error();
    }

    // 남는 것이 없을 때까지 새 단계를 이어 보낸다.
    void Drain() noexcept {
        for (uint32 pass = 0; pass < 100 && bed->Rpcs().PendingCalls(bed->Connection(at)) != 0;
             ++pass) {
            (void)bed->Sync(FullPacket);
            Send();
            while (Deliver()) {
            }
        }

        CHECK(bed->Rpcs().PendingCalls(bed->Connection(at)) == 0);
    }

    RpcEventBed* bed;
    uint32 at;
    TestMessages messages;
};

// 송신 단계마다 메시지를 하나만 받는다.
class OneAtATime final : public NetMessageSender {
public:
    explicit OneAtATime(TestMessages& messages) noexcept : messages_(&messages) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions& options) noexcept override {
        full = true;
        return messages_->TrySendMessage(message, options);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return {.now = full ? 0 : NetMaxReliableMessageBytes,
                .largest = NetMaxReliableMessageBytes};
    }

    bool WantsNotes() const noexcept override {
        return messages_->WantsNotes();
    }

    bool full = false;

private:
    TestMessages* messages_;
};

TEST(NetRpcLarge_KeepTheOrder) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    RpcEvents& theirs = bed.Server(object);
    RpcEvents& mine = *bed.On(object);
    Courier courier(bed, types.allocator);
    theirs.SendTell(1);
    theirs.SendLoad(BytesOf(types.allocator, 1'500));
    theirs.SendTell(2);
    theirs.SendLoad(BytesOf(types.allocator, 2'000));
    theirs.SendTell(3);
    CHECK((bed.last.drop == NetRpcDrop::None && bed.Rpcs().PendingCalls(bed.Connection()) == 5));
    bed.Pass();
    courier.Send();
    CHECK(courier.messages.Count() == 0); // 앞에 확정되지 않은 것이 있다
    CHECK(bed.Sync(FullPacket) == 1);
    CHECK((IsLog(mine.log, {1}) && bed.Client().replication.WaitingRpcCount() == 2));
    bed.Pass();
    courier.Send();
    courier.Send(); // 가는 중에는 다시 보내지 않는다
    CHECK((courier.messages.Count() == 1 && bed.Sent(StatRpcLarge) == 1));
    CHECK(bed.Sync(FullPacket) == 0); // 메시지만 남은 객체는 레코드를 만들지 않는다
    CHECK(courier.Deliver());
    CHECK((IsLog(mine.log, {1, 1'500, 2}) && HasBytes(mine, 1'500)));
    courier.Send();
    CHECK(courier.Deliver());
    CHECK((IsLog(mine.log, {1, 1'500, 2, 2'000, 3}) && HasBytes(mine, 2'000)));
    CHECK((bed.Sent(StatRpcLarge) == 2 && bed.Sent(StatRpcConfirmed) == 5));
    CHECK((bed.Sent(StatRpcResent) == 0 && bed.Got(StatRpcDuplicate) == 0));
    CHECK((bed.Rpcs().PendingCalls(bed.Connection()) == 0 && bed.Sync() == 0));
}

TEST(NetRpcLarge_SizesAreLimited) {
    ReplicationTypes types;
    struct Case {
        NetRpcSettings settings;
        usize fits;
        usize exceeds;
    };

    const Case cases[] = {
        {{}, 16'300, 16'400},
        {{.maxLargeBytes = 5'000}, 4'900, 5'000},
        {{.maxPendingBytes = 6'000}, 2'900, 3'000},
        {{.maxLargeBytes = 10'000'000}, 60'000, 60'001},
        {{.maxLargeBytes = 0}, 1'000, 1'200},
    };
    for (const Case& test : cases) {
        RpcEventBed bed(types, {.settings = test.settings});
        const auto object = bed.Add();
        RpcEvents& theirs = bed.Server(object);
        theirs.SendPour({}, BytesOf(types.allocator, test.exceeds));
        CHECK(bed.last.drop ==
              (test.exceeds > 60'000 ? NetRpcDrop::BadArgument : NetRpcDrop::TooLarge));
        theirs.SendPour(WeakObjectRef<Object>(theirs.Handle()),
                        BytesOf(types.allocator, test.fits));
        CHECK(bed.last.drop == NetRpcDrop::None);
        theirs.SendSpray(BytesOf(types.allocator, 1'500)); // 비신뢰는 패킷까지다
        CHECK(bed.last.drop == NetRpcDrop::TooLarge);
        Courier courier(bed, types.allocator);
        courier.Drain();
        const RpcEvents& mine = *bed.On(object);
        CHECK((HasBytes(mine, test.fits) && mine.target == mine.Handle()));
    }
}

// 흐름 하나의 64 KiB에는 들지 않고, 연결 전체의 상한에는 든다.
TEST(NetRpcLarge_CountTowardTheConnection) {
    ReplicationTypes types;
    {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        for (uint32 call = 0; call < 6; ++call) {
            bed.Server(object).SendPour({}, BytesOf(types.allocator, 16'000));
        }

        CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);
        Courier courier(bed, types.allocator);
        courier.Drain();
        CHECK(bed.HeardCount(object) == 6);
    }

    RpcEventBed bed(types, {.settings = {.maxPendingBytes = 40'000}});
    LogCounter logs(types.allocator);
    const auto object = bed.Add();
    for (uint32 call = 0; call < 2; ++call) {
        bed.Server(object).SendPour({}, BytesOf(types.allocator, 16'000));
        CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);
    }

    bed.Server(object).SendPour({}, BytesOf(types.allocator, 16'000));
    CHECK((bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::Overflow &&
           logs.errors == 1));
    Courier courier(bed, types.allocator);
    bed.Pass();
    courier.Send(); // 닫을 연결로는 보내지 않는다
    CHECK(courier.messages.Count() == 0);
}

// 메시지는 레코드보다 먼저 닿을 수 있다. 상대가 객체와 회차를 확인하기 전에는 보내지 않는다.
TEST(NetRpcLarge_WaitForTheCreation) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    Courier courier(bed, types.allocator);
    bed.Pass();
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    CHECK(bed.last.drop == NetRpcDrop::None);
    for (const bool arrives : {false, true}) {
        bed.Pass();
        courier.Send();
        TestPacket packet;
        bed.Write(packet);
        REQUIRE(packet.bytes != 0);
        courier.Send();
        CHECK(courier.messages.Count() == 0);
        if (arrives) {
            CHECK(bed.Read(packet) == ErrorCode::None);
            courier.Send(); // 확인을 받아야 안다
            CHECK(courier.messages.Count() == 0);
        }

        bed.Resolve(packet, arrives);
    }

    bed.Pass();
    courier.Send();
    CHECK(courier.Deliver());
    CHECK((bed.HeardCount(object) == 1 && HasBytes(*bed.On(object), 1'500)));
}

// 더한 부분도 그 구성이 확정된 뒤다. 가는 중에 그 부분을 없애도 뒤가 막히지 않는다.
TEST(NetRpcLarge_WaitForAnAddedPart) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Courier courier(bed, types.allocator);
    const auto voice = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.AddSubobject(object.id, voice.Handle(), bed.server.context));
    bed.Pass();
    bed.server.Get(voice).SendLoad(BytesOf(types.allocator, 1'500));
    CHECK(bed.last.drop == NetRpcDrop::None);
    courier.Send();
    TestPacket packet;
    bed.Write(packet);
    CHECK(bed.Read(packet) == ErrorCode::None);
    courier.Send();
    CHECK(courier.messages.Count() == 0);
    bed.Resolve(packet, true);
    courier.Send();
    CHECK(courier.Deliver());
    const RpcEvents* here = bed.Client().Get<RpcEvents>(object.id, 1);
    REQUIRE(here != nullptr);
    CHECK(HasBytes(*here, 1'500));

    // 부분이 먼저 없어진다.
    bed.server.Get(voice).SendLoad(BytesOf(types.allocator, 1'600));
    bed.Pass();
    courier.Send();
    CHECK(courier.messages.Count() == 1);
    CHECK(bed.server.replication.RemoveSubobject(voice.Handle()));
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    CHECK((bed.Client().replication.PartCount(object.id) == 1 && bed.HeardCount(object) == 0));
    CHECK(courier.Deliver());
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 1 && bed.Heard(object, 1, 1)));
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    CHECK(bed.Heard(object, 1, 2));
}

// 큰 것이 자리를 기다리는 동안 뒤의 것이 먼저 확정된다. 그 뒤에 부분이 없어져도 순번을 다시 쓰지
// 않는다.
TEST(NetRpcLarge_PassedSequencesAreNotReused) {
    ReplicationTypes types;
    for (const bool tooLarge : {false, true}) {
        RpcEventBed bed(types);
        LogCounter logs(types.allocator);
        const auto object = bed.Add();
        const auto voice = bed.server.Make<RpcEvents>();
        CHECK(bed.server.replication.AddSubobject(object.id, voice.Handle(), bed.server.context));
        (void)bed.Sync();
        Courier courier(bed, types.allocator);
        bed.server.Get(voice).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Server(object).SendTell(1);
        (void)bed.Sync(); // 자리가 없어 작은 것만 갔다
        CHECK((bed.HeardCount(object) == 0 && bed.Client().replication.WaitingRpcCount() == 1));
        if (tooLarge) {
            courier.messages.room.largest = 1'000;
            courier.Send();
            CHECK((logs.errors == 1 && bed.SendDrops(NetRpcDrop::TooLarge) == 1));
        } else {
            CHECK(bed.server.replication.RemoveSubobject(voice.Handle()));
            bed.Pass();
            CHECK(bed.SendDrops(NetRpcDrop::PartGone) == 1);
        }

        CHECK(courier.messages.attempts == 0);
        bed.Server(object).SendTell(2);
        (void)bed.Sync();
        (void)bed.Sync();
        CHECK((bed.Heard(object, 1, 2) && bed.Got(StatRpcDuplicate) == 0));
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
    }
}

// 보낼 수 없는 것이 흐름의 끝이면 순번을 되돌린다. 레코드 하나도 쓰지 않는다.
TEST(NetRpcLarge_UnsentOnesLeaveNothing) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Courier courier(bed, types.allocator);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    courier.messages.room.largest = 1'000;
    bed.Pass();
    courier.Send();
    CHECK((logs.errors == 1 && bed.Sync() == 0));
    bed.Server(object).SendTell(1);
    CHECK((bed.Sync() == 1 && bed.Heard(object, 1, 1) && bed.Got(StatRpcEmpty) == 0));

    // 복제를 끝내는 객체도 그 때문에 남지 않는다.
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.server.replication.StopReplication(object.id, bed.server.context);
    (void)bed.Sync();
    CHECK(bed.Client().host.detached == 0);
    courier.Send();
    (void)bed.Sync();
    CHECK((logs.errors == 2 && bed.Client().host.detached == 1));
}

// 파괴 레코드에는 큰 것이 들어가지 않는다. 빈 순번이 대신 가서 뒤의 것이 돈다. 메시지와 파괴는
// 어느 쪽이 먼저 닿아도 된다.
TEST(NetRpcLarge_EndingObjectsCarryEmptySequences) {
    ReplicationTypes types;
    enum class Order : uint8 {
        NeverSent,
        MessageFirst,
        DestroyFirst,
        DestroyWaits, // 파괴가 먼저 왔지만 시작 처리를 기다린다
        SmallFirst,   // 보내기 전에 뒤의 작은 것이 먼저 확정됐다
    };
    for (const Order order : {Order::NeverSent, Order::MessageFirst, Order::DestroyFirst,
                              Order::DestroyWaits, Order::SmallFirst}) {
        String text(types.allocator);
        LogCounter logs(types.allocator, &text);
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Recorder recorder(types.allocator);
        recorder.Listen(bed.On(object));
        Courier courier(bed, types.allocator);
        const bool sent = order != Order::NeverSent && order != Order::SmallFirst;
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Pass();
        if (sent) {
            courier.Send();
            CHECK(courier.messages.Count() == 1);
        }

        bed.Server(object).SendTell(7);
        if (order == Order::SmallFirst) {
            (void)bed.Sync();
            CHECK((recorder.heard.IsEmpty() && bed.Rpcs().PendingCalls(bed.Connection()) == 1));
        }

        const uint32 warnings = logs.warnings;
        bed.server.replication.Unregister(object.id);
        CHECK((bed.SendDrops(NetRpcDrop::WithObject) == 1 && logs.warnings == warnings + 1));
        CHECK(text.View().Contains("RpcEvents::Load"));
        bed.Client().host.playing = order != Order::DestroyWaits;
        if (order == Order::MessageFirst) {
            CHECK(courier.Deliver());
            CHECK(IsLog(recorder.heard, {1'500}));
        }

        (void)bed.Sync(FullPacket);
        if (order == Order::DestroyFirst) {
            CHECK((courier.Deliver() && bed.ReceiveDrops(NetRpcDrop::NoObject) == 1));
        } else if (order == Order::DestroyWaits) {
            CHECK((bed.Client().host.destroyed == 0 && courier.Deliver()));
            CHECK((bed.Got(StatRpcDuplicate) == 1 && recorder.heard.IsEmpty()));
            bed.Client().host.playing = true;
        }

        bed.Started();
        CHECK(bed.Client().host.destroyed == 1);
        CHECK(order == Order::MessageFirst ? IsLog(recorder.heard, {1'500, 7})
                                           : IsLog(recorder.heard, {7}));
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
        (void)bed.Sync();
        CHECK(bed.server.replication.IsSettled(bed.Connection()));
    }
}

// 메시지를 받았지만 확인이 늦다. 파괴의 빈 순번은 겹친 것이고, 큰 것은 한 번만 돈다.
TEST(NetRpcLarge_ReadMessagesAreNotRepeated) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    LogCounter logs(types.allocator);
    const auto object = bed.Add();
    Recorder recorder(types.allocator);
    recorder.Listen(bed.On(object));
    Courier courier(bed, types.allocator);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Pass();
    courier.Send();
    CHECK(courier.Read(courier.messages.Front()) == ErrorCode::None);
    bed.Server(object).SendTell(1);
    bed.server.replication.Unregister(object.id);
    (void)bed.Sync(FullPacket);
    CHECK((IsLog(recorder.heard, {1'500, 1}) && bed.Got(StatRpcDuplicate) == 1));
    CHECK(bed.Client().host.destroyed == 1);
    // 이제 온 확인은 아무 일도 하지 않는다. 버린 것으로 이미 세었다.
    bed.server.replication.OnMessageDelivered(bed.Connection(), courier.messages.FrontSequence());
    courier.messages.Pop();
    CHECK((bed.Sent(StatRpcConfirmed) == 1 && bed.SendDrops(NetRpcDrop::WithObject) == 1));
}

// 복제를 끝내는 객체는 큰 것까지 도착한 뒤에 놓는다.
TEST(NetRpcLarge_StoppingWaitsForThem) {
    ReplicationTypes types;
    for (const bool sent : {true, false}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Recorder recorder(types.allocator);
        recorder.Listen(bed.On(object));
        Courier courier(bed, types.allocator);
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Pass();
        if (sent) {
            courier.Send();
        }

        bed.server.replication.StopReplication(object.id, bed.server.context);
        (void)bed.Sync();
        (void)bed.Sync();
        CHECK(bed.Client().host.detached == 0);
        courier.Send();
        CHECK(courier.Deliver());
        (void)bed.Sync(); // 확인만으로 끊는 레코드가 준비된다
        CHECK((bed.Client().host.detached == 1 && IsLog(recorder.heard, {1'500})));
    }
}

// 가는 중에 범위를 나갔다 온다. 새 회차에서는 옛것이다.
TEST(NetRpcLarge_LeavingTheScopeEndsThem) {
    ReplicationTypes types;
    for (const bool returns : {true, false}) {
        RpcEventBed bed(types);
        const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly});
        Courier courier(bed, types.allocator);
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Pass();
        courier.Send();
        CHECK(bed.server.replication.SetOwner(object.id, 0));
        (void)bed.Sync();
        CHECK(bed.On(object) == nullptr);
        if (returns) {
            CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
            (void)bed.Sync();
            bed.Server(object).SendTell(1);
        }

        CHECK(courier.Deliver());
        CHECK(bed.ReceiveDrops(returns ? NetRpcDrop::StaleEpoch : NetRpcDrop::NoObject) == 1);
        (void)bed.Sync();
        CHECK((!returns || bed.Heard(object, 1, 1)));
        CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
    }
}

// 멈춘 객체에 가는 중이던 것은 도착한다. 아직 가지 않은 것은 버린다.
TEST(NetRpcLarge_PausedObjectsKeepWhatIsOnTheWay) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = true});
    Courier courier(bed, types.allocator);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Pass();
    courier.Send();
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'600));
    CHECK(bed.server.replication.SetOwner(object.id, 0));
    (void)bed.Sync();
    CHECK((courier.Deliver() && bed.HeardCount(object) == 1));
    courier.Send();
    CHECK((courier.messages.Count() == 0 && bed.SendDrops(NetRpcDrop::OutOfScope) == 1));
    CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
    (void)bed.Sync();
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'700));
    courier.Drain();
    CHECK(IsLog(bed.On(object)->log, {1'500, 1'700}));
}

// 받는 연결마다 따로 간다. 하나가 늦어도 다른 것을 막지 않는다.
TEST(NetRpcLarge_EachConnectionHasItsOwn) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 2});
    const auto object = bed.Add();
    Courier first(bed, types.allocator, 0);
    Courier second(bed, types.allocator, 1);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Pass();
    first.Send();
    second.Send();
    CHECK((first.Deliver() && second.messages.Count() == 1));
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'600));
    first.Send();
    second.Send();
    CHECK((first.Deliver() && bed.HeardCount(object, 0) == 2 && bed.HeardCount(object, 1) == 0));
    // 나간 연결의 확인은 갈 곳이 없다.
    bed.server.replication.RemoveConnection(bed.Connection(1));
    bed.server.replication.OnMessageDelivered(bed.Connection(1), second.messages.FrontSequence());
    second.Send();
    CHECK((second.messages.Count() == 1 && bed.Rpcs().PendingCalls(bed.Connection(0)) == 0));
}

// 한 단계에 하나만 들어가도 모두 차례가 온다.
TEST(NetRpcLarge_ObjectsTakeTurns) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const RpcEventBed::Object objects[] = {bed.Add(), bed.Add(), bed.Add()};
    for (const auto& object : objects) {
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    }

    Courier courier(bed, types.allocator);
    OneAtATime narrow(courier.messages);
    for (uint32 pass = 0; pass < 5; ++pass) {
        bed.Server(objects[0]).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Pass();
        narrow.full = false;
        bed.Rpcs().SendMessages(bed.Connection(), narrow);
        CHECK((courier.messages.Count() == 1 && courier.Deliver()));
    }

    CHECK((bed.HeardCount(objects[1]) == 1 && bed.HeardCount(objects[2]) == 1));
    courier.Drain();
    CHECK(bed.HeardCount(objects[0]) == 6);
}

// 자리나 메모리가 없으면 다음 단계에 보낸다.
TEST(NetRpcLarge_WaitForRoom) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Courier courier(bed, types.allocator);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Pass();
    courier.messages.room.now = 1'000;
    courier.Send();
    CHECK(courier.messages.attempts == 0);
    courier.messages.room.now = NetMaxReliableMessageBytes;
    courier.messages.failure = ErrorCode::OutOfMemory;
    courier.Send();
    CHECK((courier.messages.attempts == 1 && bed.Sent(StatRpcLarge) == 0));
    courier.messages.failure = ErrorCode::None;
    courier.messages.room.largest = 0; // 닫는 중이다
    courier.Send();
    CHECK(courier.messages.attempts == 1);
    courier.messages.room.largest = NetMaxReliableMessageBytes;
    courier.Drain();
    CHECK(bed.HeardCount(object) == 1);
}

// 인자가 가리키는 새 객체가 도착할 때까지 기다린다. 뒤의 작은 것도 앞서 가지 않는다.
TEST(NetRpcLarge_ArgumentsWaitForTheirObjects) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto other = bed.Add({.sync = false});
    Courier courier(bed, types.allocator);
    bed.Pass();
    bed.Server(object).SendPour(WeakObjectRef<Object>(other.root.Handle()),
                                BytesOf(types.allocator, 1'500));
    bed.Server(object).SendTell(1);
    bed.Pass();
    courier.Send();
    CHECK(courier.messages.Count() == 0);
    TestPacket packet;
    bed.Write(packet, 0, FullPacket);
    CHECK((bed.Read(packet) == ErrorCode::None && bed.HeardCount(object) == 0));
    CHECK(bed.Client().replication.WaitingRpcCount() == 0);
    bed.Resolve(packet, true);
    courier.Drain();
    const RpcEvents& mine = *bed.On(object);
    CHECK((IsLog(mine.log, {1'500, 1}) && HasBytes(mine, 1'500)));
    CHECK((bed.On(other) != nullptr && mine.target == bed.On(other)->Handle()));
}

// 대상이 시작하기를 기다린다. 이미 확인한 것이라 다시 오지 않는다.
TEST(NetRpcLarge_WaitForTheStart) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Courier courier(bed, types.allocator);
    bed.Client().host.playing = false;
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Pass();
    courier.Send();
    CHECK((courier.Deliver() && bed.Rpcs().PendingCalls(bed.Connection()) == 0));
    CHECK((bed.HeardCount(object) == 0 && bed.Client().replication.WaitingRpcCount() == 1));
    bed.Client().host.playing = true;
    bed.Started();
    CHECK((bed.HeardCount(object) == 1 && HasBytes(*bed.On(object), 1'500)));
}

// 등록 전에 부른 것도 쥔다. 큰 것의 상한은 따로다.
TEST(NetRpcLarge_CallsBeforeTheRegistrationAreHeld) {
    ReplicationTypes types;
    RpcEventBed bed(types,
                    {.settings = {.maxPendingBytes = 1024 * 1024, .maxLargeBytes = 64 * 1024}});
    RpcEventBed::Object object{.root = bed.server.Make<RpcEvents>()};
    bed.Expect(object.root.Handle(), object.root.Handle());
    RpcEvents& theirs = bed.Server(object);
    theirs.SendPour({}, BytesOf(types.allocator, 40'000));
    CHECK((bed.last.held && bed.last.drop == NetRpcDrop::None));
    // 작은 것 16 KiB는 큰 것과 무관하다.
    for (uint32 call = 0; call < 15; ++call) {
        theirs.SendLoad(BytesOf(types.allocator, 1'000));
        CHECK(bed.last.held);
    }

    theirs.SendPour({}, BytesOf(types.allocator, 30'000));
    CHECK((!bed.last.held && bed.last.drop == NetRpcDrop::TooEarly));
    theirs.SendPour({}, BytesOf(types.allocator, 20'000));
    CHECK((bed.last.held && bed.Rpcs().HeldCalls() == 17));
    bed.Forget(object.root.Handle());
    object.id = bed.Register(object.root.Handle(), {});
    Courier courier(bed, types.allocator);
    (void)bed.Sync(FullPacket);
    CHECK(bed.Rpcs().HeldCalls() == 0);
    courier.Drain();
    const RpcEvents& mine = *bed.On(object);
    REQUIRE(mine.log.Size() == 17);
    CHECK((mine.log[0] == 40'000 && mine.log[1] == 1'000 && mine.log[16] == 20'000));
    CHECK(HasBytes(mine, 20'000));

    // 등록되지 않으면 크기와 무관하게 센다.
    RpcEventBed::Object lost{.root = bed.server.Make<RpcEvents>()};
    bed.Expect(lost.root.Handle(), lost.root.Handle());
    bed.Server(lost).SendPour({}, BytesOf(types.allocator, 40'000));
    CHECK(bed.last.held);
    bed.Forget(lost.root.Handle());
    bed.Pass();
    CHECK((bed.Rpcs().HeldCalls() == 0 && bed.CallDrops(NetRpcDrop::NotRegistered) == 1));
}

// 등록된 객체가 등록되지 않은 것을 가리킨다. 큰 것 하나만으로는 기다리기를 그만두지 않는다.
TEST(NetRpcLarge_OneLargeCallMayWaitForItsArgument) {
    ReplicationTypes types;
    RpcEventBed bed(types,
                    {.settings = {.maxPendingBytes = 1024 * 1024, .maxLargeBytes = 64 * 1024}});
    const auto object = bed.Add();
    RpcEventBed::Object other{.root = bed.server.Make<RpcEvents>()};
    bed.Expect(other.root.Handle(), other.root.Handle());
    const WeakObjectRef<Object> pending(other.root.Handle());
    RpcEvents& theirs = bed.Server(object);
    theirs.SendPour(pending, BytesOf(types.allocator, 40'000));
    CHECK((bed.last.held && bed.Rpcs().HeldCalls() == 1));
    (void)bed.Sync();
    CHECK(bed.Rpcs().HeldCalls() == 1);
    // 둘이 상한의 절반을 넘으면 기다리지 않는다. 가리킨 것은 null이다.
    theirs.SendPour(pending, BytesOf(types.allocator, 1'500));
    CHECK((bed.last.drop == NetRpcDrop::None && bed.Rpcs().HeldCalls() == 0));
    Courier courier(bed, types.allocator);
    courier.Drain();
    CHECK((IsLog(bed.On(object)->log, {40'000, 1'500}) && bed.On(object)->target.IsNull()));

    theirs.SendPour(pending, BytesOf(types.allocator, 40'000));
    CHECK(bed.Rpcs().HeldCalls() == 1);
    bed.Forget(other.root.Handle());
    other.id = bed.Register(other.root.Handle(), {});
    (void)bed.Sync();
    courier.Drain();
    CHECK(bed.HeardCount(object) == 3);
    CHECK((bed.On(other) != nullptr && bed.On(object)->target == bed.On(other)->Handle()));
}

// 받기를 멈춘 접속은 그 까닭으로 센다.
TEST(NetRpcLarge_EndedConnectionsSayWhy) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Courier courier(bed, types.allocator);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Pass();
    courier.Send();
    bed.Client().replication.EndRpcs(bed.Client().context, NetRpcDrop::Disconnected);
    CHECK((courier.Deliver() && bed.ReceiveDrops(NetRpcDrop::Disconnected) == 1));
    CHECK(bed.HeardCount(object) == 0);
}

struct Forged {
    explicit Forged(Allocator& allocator) noexcept : bytes(allocator) {
    }

    void Take(Span<const uint8> message) noexcept {
        NetBitReader reader(message);
        CHECK(reader.ReadBits(NetBitsPerByte) == NetRpcMessageKind);
        header = ReadRpcHeader(reader);
        item = ReadRpcMessage(reader, header.indexBits, 1U << 20U, &tick);
        CHECK((!reader.HasFailed() && item.large && item.reliable && item.live));
        CHECK(bytes.TryResize(item.length / NetBitsPerByte + 1));
        for (uint32 bit = 0; bit < item.length; ++bit) {
            bytes[bit / 8] |= static_cast<uint8>((reader.ReadBool() ? 1U : 0U) << (bit % 8));
        }
    }

    Array<uint8> Make(Allocator& allocator, int32 extra) const noexcept {
        Array<uint8> message(allocator);
        CHECK(message.TryResize(4'096));
        NetBitWriter writer(Span<uint8>(message.Data(), message.Size()));
        WriteRpcMessage(writer, header, &tick, item);
        WriteRpcBits(writer, bytes.View(), item.length);
        writer.AlignToByte();
        for (int32 more = 0; more < extra; ++more) {
            writer.WriteBits(0, NetBitsPerByte);
        }

        const usize size = writer.View().Size() - static_cast<usize>(extra < 0 ? -extra : 0);
        CHECK((!writer.HasOverflowed() && message.TryResize(size)));
        return message;
    }

    NetRpcHeader header{};
    NetRpcItem item{};
    uint32 tick = 0;
    Array<uint8> bytes;
};

// 틀린 서버의 메시지는 접속을 끝낸다. 엇갈린 것은 세고 넘어간다.
TEST(NetRpcLarge_ClientsCheckEveryMessage) {
    ReplicationTypes types;
    struct Case {
        void (*change)(Forged& forged) noexcept;
        int32 extra;
        ErrorCode error;
        NetRpcDrop drop;
    };

    const auto number = [&](StringView name) noexcept {
        const NetTypeSchema& type = *types.table.At(types.table.Find(TypeIdOf<RpcEvents>()));
        uint8 at = 0;
        while (type.Rpcs()[at].FullName() != name) {
            ++at;
        }

        return at;
    };
    static uint8 ask;
    static uint8 flash;
    ask = number("RpcEvents::Ask");
    flash = number("RpcEvents::Flash");
    constexpr ErrorCode Corrupt = ErrorCode::CorruptData;
    constexpr ErrorCode Fine = ErrorCode::None;
    constexpr NetRpcDrop None = NetRpcDrop::None;
    const Case cases[] = {
        {[](Forged&) noexcept {}, 0, Fine, None},
        {[](Forged&) noexcept {}, 1, Corrupt, None},
        {[](Forged&) noexcept {}, -1, Corrupt, None},
        {[](Forged&) noexcept {}, -1'400, Corrupt, None},
        {[](Forged& it) noexcept { ++it.header.indexBits; }, 0, Corrupt, None},
        {[](Forged& it) noexcept { it.header.worldEpoch ^= 1U; }, 0, Fine, None},
        {[](Forged& it) noexcept { it.item.sequence = 1; }, 0, Corrupt, None},
        {[](Forged& it) noexcept { it.item.sequence = 65'535; }, 0, Fine, None},
        {[](Forged& it) noexcept { it.item.number = 200; }, 0, Corrupt, None},
        {[](Forged& it) noexcept { it.item.number = ask; }, 0, Corrupt, None},
        {[](Forged& it) noexcept { it.item.number = flash; }, 0, Corrupt, None},
        {[](Forged& it) noexcept { --it.item.length; }, 0, Corrupt, None},
        {[](Forged& it) noexcept { it.item.object = NetObjectId(0, 0); }, 0, Corrupt, None},
        {[](Forged& it) noexcept { ++it.item.stream; }, 0, Fine, NetRpcDrop::StaleEpoch},
        {[](Forged& it) noexcept { it.item.part = NetObjectReference::AddedPart + 9; }, 0, Fine,
         NetRpcDrop::NoObject},
        {[](Forged& it) noexcept { it.item.object = NetObjectId(it.item.object.Index() + 1, 0); },
         0, Fine, NetRpcDrop::NoObject},
        {[](Forged& it) noexcept {
             it.item.object = NetObjectId(it.item.object.Index(),
                                          static_cast<uint8>(it.item.object.Generation() + 1));
         },
         0, Fine, NetRpcDrop::NoObject},
    };
    for (const Case& test : cases) {
        LogCounter logs(types.allocator);
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Courier courier(bed, types.allocator);
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Pass();
        courier.Send();
        Forged forged(types.allocator);
        forged.Take(courier.messages.Front());
        test.change(forged);
        const Array<uint8> message = forged.Make(types.allocator, test.extra);
        CHECK(courier.Read(message.View()) == test.error);
        CHECK((test.drop == None || bed.ReceiveDrops(test.drop) == 1));
        // 진짜가 뒤에 온다. 끝난 접속은 더 읽지 않는다.
        const bool ran = bed.HeardCount(object) == 1;
        CHECK(courier.Read(courier.messages.Front()) == test.error);
        // 부분이 없는 것은 순번을 썼다.
        const bool used = ran || (test.drop == NetRpcDrop::NoObject && forged.item.part != 0);
        CHECK((bed.HeardCount(object) == 1) == (test.error == Fine && (ran || !used)));
    }

    // 아직 아무것도 받지 않은 접속은 번호의 폭을 모른다.
    ClientSide fresh(types);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Courier courier(bed, types.allocator);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Pass();
    courier.Send();
    const auto read = fresh.replication.ReadMessage(courier.messages.Front(), fresh.context);
    CHECK((!read && read.Error() == Corrupt));
}

TEST(NetRpcLarge_RetryWithoutMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    enum class Step : uint8 {
        Call,
        Send,
        Read
    };
    for (const Step step : {Step::Call, Step::Send, Step::Read}) {
        uint32 failures = 0;
        uint32 cuts = 0;
        bool finished = false;
        for (uint64 attempt = 1; !finished && attempt < 200; ++attempt) {
            RpcEventBed bed(types);
            const auto object = bed.Add();
            Courier courier(bed, types.allocator);
            const Array<uint8> bytes = BytesOf(types.allocator, 1'500);
            const auto arm = [&](Step at) noexcept {
                if (at == step) {
                    failing.FailOnAttempt(attempt);
                }
            };
            const auto disarm = [&](Step at) noexcept {
                finished = finished || (at == step && failing.Attempts() < attempt);
                failing.DisableFailure();
            };
            arm(Step::Call);
            bed.Server(object).SendLoad(bytes);
            disarm(Step::Call);
            if (step == Step::Call && !finished) {
                // 닿는다고 약속한 것을 잃었으므로 받을 연결을 닫는다.
                CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::Memory);
                ++failures;
                continue;
            }

            CHECK(bed.last.drop == NetRpcDrop::None);
            bed.Server(object).SendTell(1);
            bed.Pass();
            arm(Step::Send);
            courier.Send();
            disarm(Step::Send);
            if (step == Step::Send && !finished) {
                if (courier.messages.Count() == 0) {
                    CHECK(bed.Sent(StatRpcLarge) == 0);
                    ++failures;
                    courier.Send();
                } else { // 잃은 것은 캡처의 쪽지뿐이다
                    CHECK(courier.messages.IsFrontNoteCut());
                    ++cuts;
                }
            }

            REQUIRE(courier.messages.Count() == 1);
            arm(Step::Read);
            const bool read = courier.Deliver();
            disarm(Step::Read);
            if (step == Step::Read && !finished) {
                // 읽은 뒤에 실패했으면 도는 것만 미뤄진다.
                CHECK((read || courier.messages.error == ErrorCode::OutOfMemory));
                failures += read ? 0 : 1;
                CHECK((read || courier.Deliver()));
            }

            (void)bed.Sync();
            bed.Started();
            CHECK(IsLog(bed.On(object)->log, {1'500, 1}));
            CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
        }

        CHECK((finished && failures >= 2));
        CHECK((cuts != 0) == (step == Step::Send));
    }
}

TEST(NetRpcLarge_ChangedBitsAreHarmless) {
    ReplicationTypes types;
    RandomStream random(0x4C41'5248);
    LogCounter logs(types.allocator);
    uint32 rejected = 0;
    uint32 accepted = 0;
    for (uint32 round = 0; round < 400; ++round) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        Courier courier(bed, types.allocator);
        bed.Server(object).SendPour(WeakObjectRef<Object>(object.root.Handle()),
                                    BytesOf(types.allocator, 1'200));
        bed.Pass();
        courier.Send();
        Array<uint8> bytes(types.allocator);
        CHECK(bytes.TryAppend(courier.messages.Front()));
        for (uint32 flips = random.NextUInt32Below(4) + 1; flips != 0; --flips) {
            const auto bits = static_cast<uint32>(bytes.Size() * 8);
            const uint32 bit = random.NextUInt32Below(2) == 0
                                   ? 8 + random.NextUInt32Below(150)
                                   : 8 + random.NextUInt32Below(bits - 8);
            bytes[bit / 8] = static_cast<uint8>(bytes[bit / 8] ^ (1U << (bit % 8)));
        }

        const ErrorCode error = courier.Read(bytes.View());
        CHECK(error != ErrorCode::OutOfMemory);
        ++(error == ErrorCode::None ? accepted : rejected);
        CHECK(bed.HeardCount(object) <= 1);
    }

    CHECK((rejected > 50 && accepted > 50));
}

// 패킷을 잃고, 메시지가 늦고, 자리가 없다가 생기고, 객체가 드나들고 없어진다. 같은 회차 안에서는
// 부른 순서로 빠짐없이 돈다.
TEST(NetRpcLarge_RandomTrafficKeepsTheOrder) {
    ReplicationTypes types;
    for (uint32 seed = 1; seed <= 12; ++seed) {
        RandomStream random(seed * 6'163);
        RpcEventBed bed(types);
        const RpcEventBed::Object objects[] = {bed.Add(), bed.Add(), bed.Add()};
        Array<int32> called[] = {Array<int32>(types.allocator), Array<int32>(types.allocator),
                                 Array<int32>(types.allocator)};
        Courier courier(bed, types.allocator);
        struct Flying {
            TestPacket packet;
            bool arrived = false;
        };
        Array<UniquePtr<Flying>> flying(types.allocator);
        const auto settle = [&](usize at) noexcept {
            bed.Resolve(flying[at]->packet, flying[at]->arrived);
            (void)flying.TryRemoveAt(at);
        };
        int32 next = 0;
        for (uint32 round = 0; round < 400; ++round) {
            const usize which = random.NextUInt32Below(3);
            const uint32 kind = random.NextUInt32Below(6);
            if (kind < 2 && round < 300) {
                const int32 size = 1'200 + next++ % 800;
                bed.Server(objects[which])
                    .SendLoad(BytesOf(types.allocator, static_cast<usize>(size)));
                CHECK(called[which].TryPushBack(size));
            } else if (kind < 5 && round < 300) {
                bed.Server(objects[which]).SendTell(next % 1'000);
                CHECK(called[which].TryPushBack(next++ % 1'000));
            }

            if (random.NextUInt32Below(5) == 0) {
                bed.Server(objects[which]).score = static_cast<int32>(round);
                bed.server.Mark(objects[which].root.Handle(), "score");
            }

            bed.Pass();
            courier.messages.room.now =
                random.NextUInt32Below(3) == 0 ? 1'000 : NetMaxReliableMessageBytes;
            courier.Send();
            auto sent = UniquePtr<Flying>::TryMake(types.allocator);
            REQUIRE(sent);
            bed.Write(sent.Value()->packet);
            if (sent.Value()->packet.bytes != 0) {
                sent.Value()->arrived = random.NextUInt32Below(4) != 0;
                if (sent.Value()->arrived) {
                    CHECK(bed.Read(sent.Value()->packet) == ErrorCode::None);
                }

                CHECK(flying.TryPushBack(Move(sent.Value())));
            }

            while (flying.Size() > 4 || (!flying.IsEmpty() && random.NextUInt32Below(2) == 0)) {
                settle(0);
            }

            if (random.NextUInt32Below(3) == 0) {
                (void)courier.Deliver();
            }
        }

        while (!flying.IsEmpty()) {
            settle(0);
        }

        while (courier.Deliver()) {
        }

        courier.messages.room.now = NetMaxReliableMessageBytes;
        courier.Drain();
        for (usize which = 0; which < 3; ++which) {
            const Array<int32>& heard = bed.On(objects[which])->log;
            REQUIRE(heard.Size() == called[which].Size());
            for (usize at = 0; at < heard.Size(); ++at) {
                CHECK(heard[at] == called[which][at]);
            }
        }

        CHECK(bed.Sent(StatRpcLarge) > 20);
    }
}

} // namespace net_rpc_event_large_tests_file
} // namespace rocks::net::test
