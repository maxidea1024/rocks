#include "../Private/NetRpcInbox.h"
#include "../Private/NetRpcWire.h"
#include "NetRpcEventTestSupport.h"
#include "NetRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetPacketWriter.h>
#include <TestSupport/NFailAllocator.h>

// 큰 인자가 대기열과 상한에서 작은 것과 어떻게 나뉘는지와, 그 순번과 차례다
// (Docs/Design/GameNetworking 8.17절). 두 방향을 모두 본다.
namespace rocks::net::test {
namespace net_rpc_large_queue_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;
constexpr usize BigBytes = 16'000;
constexpr usize MaxLarge = 64 * 1024;
constexpr uint64 MsNs = RpcEventBed::MsNs;

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    return bytes;
}

template <usize Count>
bool IsLog(const Array<int32>& log, const int32 (&expected)[Count]) noexcept {
    bool same = log.Size() == Count;
    for (usize at = 0; same && at < Count; ++at) {
        same = log[at] == expected[at];
    }

    return same;
}

// 단계마다 메시지 하나만 받는다.
class OnePerPass final : public NetMessageSender {
public:
    explicit OnePerPass(TestMessages& messages) noexcept : messages_(&messages) {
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

    bool full = false;

private:
    TestMessages* messages_;
};

// --- 서버 → 클라이언트 ---

void DeliverAll(RpcEventBed& bed, TestMessages& messages) noexcept {
    while (messages.DeliverNext(bed.server, bed.Client(), bed.Connection())) {
    }

    CHECK(messages.Count() == 0);
}

void Drain(RpcEventBed& bed, TestMessages& messages) noexcept {
    for (uint32 pass = 0; pass < 200 && bed.Rpcs().PendingCalls(bed.Connection()) != 0; ++pass) {
        (void)bed.Sync(FullPacket);
        (void)bed.Rpcs().SendMessages(bed.Connection(), messages);
        DeliverAll(bed, messages);
    }

    CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
}

// 시작을 기다리는 객체에 큰 것이 쌓인다. 작은 것의 상한을 쓰지 않는다.
TEST(NetRpcLargeQueue_WaitingCallsHaveTheirOwnLimit) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    TestMessages messages(types.allocator);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    const Array<uint8> bytes = BytesOf(types.allocator, BigBytes);
    constexpr uint32 Calls = 2 * NetRpcInbox::MaxQueuedBytes / BigBytes;
    for (uint32 call = 0; call < Calls; ++call) {
        bed.Server(object).SendPour({}, bytes);
        bed.Server(object).SendTell(static_cast<int32>(call));
        Drain(bed, messages);
    }

    NetClientReplication& client = bed.Client().replication;
    CHECK((!client.HasRpcOverflow() && logs.errors == 0));
    CHECK(client.WaitingRpcCount() == 2 * Calls);
    bed.Client().host.playing = true;
    bed.Started();
    const Array<int32>& log = bed.On(object)->log;
    REQUIRE(log.Size() == 2 * Calls);
    for (uint32 call = 0; call < Calls; ++call) {
        CHECK((log[2 * call] == static_cast<int32>(BigBytes) &&
               log[2 * call + 1] == static_cast<int32>(call)));
    }

    // 다 돌면 센 것도 돌아온다. 그래도 끝없이 쌓이지는 않는다.
    bed.Client().host.playing = false;
    const Array<uint8> huge = BytesOf(types.allocator, 60'000);
    bed.Rpcs().Configure({.maxLargeBytes = MaxLarge}, &bed.server.stats);
    constexpr uint32 Most = NetRpcInbox::MaxQueuedLargeBytes / 60'000;
    uint32 calls = 0;
    for (; !client.HasRpcOverflow() && calls < 2 * Most; ++calls) {
        bed.Server(object).SendPour({}, huge);
        CHECK(bed.last.drop == NetRpcDrop::None);
        Drain(bed, messages);
    }

    CHECK((calls <= Most + 1 && calls > Most - 3 && logs.errors == 1));
}

// 등록되지 않는 부분의 호출이 줄 앞에 있다. 큰 것이 그 뒤에 쌓이면 그 부분의 것을 버리고 푼다.
TEST(NetRpcLargeQueue_HeldCallsAreReleasedInTime) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    TestMessages messages(types.allocator);
    const auto object = bed.Add();
    const auto part = bed.server.Make<RpcEvents>();
    bed.Expect(part.Handle(), object.root.Handle());
    bed.server.Get(part).SendTell(9);
    REQUIRE(bed.last.held);
    const Array<uint8> bytes = BytesOf(types.allocator, BigBytes);
    constexpr int32 Before = NetRpcOutbox::MaxHeldLargeBytes / BigBytes;
    for (int32 call = 0; call < Before; ++call) {
        bed.Server(object).SendPour({}, bytes);
        CHECK(bed.last.held);
    }

    CHECK((bed.Rpcs().HeldCalls() == Before + 1 && bed.CallDrops(NetRpcDrop::TooEarly) == 0));
    bed.Server(object).SendPour({}, bytes);
    CHECK((bed.Rpcs().HeldCalls() == 0 && bed.CallDrops(NetRpcDrop::TooEarly) == 1));
    // 이제 줄이 비었으므로 상한까지 쌓이기 전에 간다.
    for (int32 call = 0; call < 20; ++call) {
        bed.Server(object).SendPour({}, bytes);
        CHECK(bed.last.drop == NetRpcDrop::None);
        Drain(bed, messages);
    }

    CHECK(bed.HeardCount(object) == static_cast<usize>(Before + 1 + 20));
    CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);
    CHECK(logs.errors == 0);
    bed.Forget(part.Handle());
}

// 단계마다 하나만 간다. 부르는 양이 달라 흐름의 차례가 바뀌어도 굶는 객체가 없다.
TEST(NetRpcLargeQueue_NoServerObjectStarves) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    TestMessages messages(types.allocator);
    OnePerPass narrow(messages);
    constexpr uint32 Count = 6;
    RpcEventBed::Object objects[Count];
    for (RpcEventBed::Object& object : objects) {
        object = bed.Add();
    }

    const Array<uint8> bytes = BytesOf(types.allocator, 1'500);
    uint32 waited[Count]{};
    usize called[Count]{};
    for (uint32 pass = 0; pass < 60; ++pass) {
        for (uint32 at = 0; at < Count; ++at) {
            // 0번은 언제나 있고, 나머지는 저마다 사이를 두고 부른다.
            if (called[at] - bed.HeardCount(objects[at]) < 2 && pass % (at * 3 + 1) == 0) {
                bed.Server(objects[at]).SendLoad(bytes);
                ++called[at];
            }
        }

        usize before[Count]{};
        for (uint32 at = 0; at < Count; ++at) {
            before[at] = bed.HeardCount(objects[at]);
        }

        (void)bed.Sync();
        narrow.full = false;
        (void)bed.Rpcs().SendMessages(bed.Connection(), narrow);
        CHECK(messages.Count() <= 1);
        DeliverAll(bed, messages);
        for (uint32 at = 0; at < Count; ++at) {
            const bool waits = called[at] != before[at];
            waited[at] = waits && bed.HeardCount(objects[at]) == before[at] ? waited[at] + 1 : 0;
            CHECK(waited[at] < Count);
        }
    }

    Drain(bed, messages);
}

// 순번 16 bit가 한 바퀴 돈다. 큰 것과 작은 것이 섞여도 순서대로 한 번씩 돈다.
TEST(NetRpcLargeQueue_ServerSequencesWrap) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    TestMessages messages(types.allocator);
    const auto object = bed.Add();
    int32 next = 0;
    bed.On(object)->hook = [](RpcEvents& events, int32 value, void* user) noexcept {
        auto& expected = *static_cast<int32*>(user);
        // 큰 것의 값은 크기다.
        CHECK((value == expected || value == 1'500));
        ++expected;
        events.log.Clear();
    };
    bed.On(object)->hookUser = &next;
    int32 calls = 0;
    while (calls < 65'500) {
        for (uint32 one = 0; one < 100; ++one) {
            bed.Server(object).SendTell(calls++);
        }

        bed.Drain(0, FullPacket);
    }

    CHECK(next == calls);
    const Array<uint8> bytes = BytesOf(types.allocator, 1'500);
    for (uint32 round = 0; round < 20; ++round) {
        for (uint32 one = 0; one < 5; ++one) {
            if (one == 2) {
                bed.Server(object).SendLoad(bytes);
                ++calls;
            } else {
                bed.Server(object).SendTell(calls++);
            }
        }

        Drain(bed, messages);
        CHECK(next == calls);
    }

    CHECK((bed.Got(StatRpcDuplicate) == 0 && bed.Client().replication.WaitingRpcCount() == 0));
}

// 큰 것이 가는 동안 뒤의 작은 것은 창까지만 앞서 간다.
TEST(NetRpcLargeQueue_SmallCallsAheadStayInTheWindow) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    TestMessages messages(types.allocator);
    const auto object = bed.Add();
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    for (int32 value = 0; value < 40; ++value) {
        bed.Server(object).SendTell(value);
    }

    bed.Pass();
    (void)bed.Rpcs().SendMessages(bed.Connection(), messages);
    for (uint32 pass = 0; pass < 5; ++pass) {
        (void)bed.Sync(FullPacket);
    }

    CHECK((messages.Count() == 1 && bed.HeardCount(object) == 0));
    CHECK(bed.Client().replication.WaitingRpcCount() == NetRpcWindow - 1);
    DeliverAll(bed, messages);
    CHECK(bed.HeardCount(object) == NetRpcWindow);
    Drain(bed, messages);
    const Array<int32>& log = bed.On(object)->log;
    REQUIRE((log.Size() == 41 && log[0] == 1'500));
    for (int32 value = 0; value < 40; ++value) {
        CHECK(log[static_cast<usize>(value) + 1] == value);
    }
}

// 복제를 끊은 객체의, 실행 중에 더한 부분에 부른 큰 것도 먼저 닿는다.
TEST(NetRpcLargeQueue_StoppedPartsStillHear) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    TestMessages messages(types.allocator);
    const auto object = bed.Add();
    const auto part = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
    (void)bed.Sync();
    RpcEvents* theirs = bed.Client().Get<RpcEvents>(object.id, 1);
    REQUIRE(theirs != nullptr);
    uint32 heard = 0;
    theirs->hook = [](RpcEvents&, int32, void* user) noexcept { ++*static_cast<uint32*>(user); };
    theirs->hookUser = &heard;
    bed.server.Get(part).SendLoad(BytesOf(types.allocator, 1'500));
    bed.server.Get(part).SendTell(1);
    bed.server.replication.StopReplication(object.id, bed.server.context);
    (void)bed.Sync();
    CHECK((heard == 0 && bed.Client().host.detached == 0));
    Drain(bed, messages);
    (void)bed.Sync();
    CHECK((heard == 2 && bed.Client().host.detached == 1));
}

// 메시지의 상한이 작아 보낼 수 없는 것만 빠지고 앞뒤는 순서대로 돈다.
TEST(NetRpcLargeQueue_OnlyTheTooLargeOneIsLost) {
    ReplicationTypes types;
    for (const uint32 at : {0u, 1u, 2u}) {
        LogCounter logs(types.allocator);
        RpcEventBed bed(types);
        TestMessages messages(types.allocator);
        messages.room.largest = 1'700;
        const auto object = bed.Add();
        for (uint32 call = 0; call < 3; ++call) {
            bed.Server(object).SendTell(static_cast<int32>(call));
            bed.Server(object).SendLoad(BytesOf(types.allocator, call == at ? 1'900 : 1'500));
        }

        Drain(bed, messages);
        const Array<int32>& log = bed.On(object)->log;
        CHECK((at == 0   ? IsLog(log, {0, 1, 1'500, 2, 1'500})
               : at == 1 ? IsLog(log, {0, 1'500, 1, 2, 1'500})
                         : IsLog(log, {0, 1'500, 1, 1'500, 2})));
        CHECK((bed.SendDrops(NetRpcDrop::TooLarge) == 1 && logs.errors == 1));
    }
}

// 뒤의 작은 것을 붙잡은 채 큰 것을 읽는다. 할당마다 실패해도 다시 와서 순서대로 돈다.
TEST(NetRpcLargeQueue_HeldCallsSurviveShortMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    uint32 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 200; ++attempt) {
        RpcEventBed bed(types);
        TestMessages messages(types.allocator);
        bed.Client().host.playing = false;
        const auto object = bed.Add();
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Server(object).SendTell(1);
        bed.Server(object).SendTell(2);
        bed.Pass();
        (void)bed.Rpcs().SendMessages(bed.Connection(), messages);
        (void)bed.Sync();
        REQUIRE((messages.Count() == 1 && bed.Client().replication.WaitingRpcCount() == 2));
        failing.FailOnAttempt(attempt);
        const bool read = messages.DeliverNext(bed.server, bed.Client(), bed.Connection());
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (!read) {
            ++failures;
            CHECK(messages.error == ErrorCode::OutOfMemory);
            CHECK(bed.Client().replication.WaitingRpcCount() == 2);
            DeliverAll(bed, messages);
        }

        CHECK(bed.Client().replication.WaitingRpcCount() == 3);
        bed.Client().host.playing = true;
        bed.Started();
        CHECK(IsLog(bed.On(object)->log, {1'500, 1, 2}));
        CHECK(bed.ReceiveDrops(NetRpcDrop::NoMemory) == 0);
    }

    CHECK((finished && failures != 0));
}

// --- 클라이언트 → 서버 ---

constexpr NetRpcSettings Free{.maxBytesPerSecond = 1.0e9, .maxLargeBytes = MaxLarge};

NetFrameOutcome DeliverOne(RpcBed& bed, TestMessages& messages) noexcept {
    CHECK(messages.Count() != 0);
    const NetFrameOutcome outcome =
        bed.receiver.ReadMessage(bed.connection, messages.Front(), bed.now, bed.tick);
    if (outcome == NetFrameOutcome::Accepted) {
        bed.sender.OnMessageDelivered(messages.FrontSequence(), &bed.client.stats);
        messages.Pop();
    }

    return outcome;
}

void SendMessages(RpcBed& bed, NetMessageSender& messages) noexcept {
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    bed.sender.SendMessages(messages, &bed.client.stats);
}

// 큰 것은 몇 개까지만 대기열에 둔다. 넘으면 풀지 않고 돌려보내고, 작은 것은 그동안에도 받는다.
TEST(NetRpcLargeQueue_ServersTakeAFewAtATime) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    LogCounter logs(types.allocator);
    RpcBed bed(types, {.settings = Free});
    TestMessages messages(types.allocator);
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    const Array<uint8> bytes = BytesOf(types.allocator, 60'000);
    for (uint32 round = 0; round < 3; ++round) {
        for (usize call = 0; call < NetServerRpcs::MaxQueuedLarge; ++call) {
            mine.SendPour({}, bytes);
            REQUIRE(bed.last.drop == NetRpcDrop::None);
            SendMessages(bed, messages);
            CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Accepted);
        }

        mine.SendPour({}, bytes);
        SendMessages(bed, messages);
        for (uint32 again = 0; again < 3; ++again) {
            failing.FailOnAttempt(1);
            CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Retry);
            CHECK(failing.Attempts() == 0); // 인자를 읽지 않았다
            failing.DisableFailure();
        }

        // 큰 것의 byte는 작은 것의 자리를 쓰지 않는다.
        for (int32 value = 0; value < 30; ++value) {
            bed.On<RpcCommands>(other.id)->SendStep(value);
        }

        (void)bed.Carry(FullPacket);
        CHECK(bed.receiver.QueuedCount() == NetServerRpcs::MaxQueuedLarge + 30);
        bed.Run();
        CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Accepted);
        bed.Run();
        CHECK(bed.receiver.QueuedCount() == 0);
    }

    CHECK(bed.server.Get(object.root).log.Size() == 3 * (NetServerRpcs::MaxQueuedLarge + 1));
    CHECK(bed.server.Get(other.root).log.Size() == 90);
    CHECK((bed.Got(StatRpcRetried) == 9 && bed.violations == 0 && bed.floods == 0));
    CHECK(logs.errors == 0);
}

// 큰 것 하나와 뒤에 붙잡힌 것까지 들어갈 자리가 있어야 받는다. 없으면 인자를 풀지 않는다.
TEST(NetRpcLargeQueue_TheLargeOneCountsItself) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    LogCounter logs(types.allocator);
    constexpr usize Most = NetServerRpcs::MaxQueuedCalls;
    // 붙잡힌 것의 수와 이미 줄에 선 것의 수다. 합이 상한이면 들어간다.
    struct Case {
        usize held;
        usize queued;
        bool fits;
    };
    for (const Case& entry : {Case{1, Most - 1, false}, Case{1, Most - 2, true},
                              Case{0, Most, false}, Case{0, Most - 1, true}}) {
        RpcBed bed(types, {.settings = Free});
        TestMessages messages(types.allocator);
        const auto object = bed.Add<RpcCommands>();
        const auto other = bed.Add<RpcCommands>();
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        mine.SendStep(0); // 흐름을 만들어 둔다
        bed.Exchange();
        mine.SendPour({}, BytesOf(types.allocator, 60'000));
        for (usize call = 0; call < entry.held; ++call) {
            mine.SendStep(1);
        }

        SendMessages(bed, messages);
        (void)bed.Carry(FullPacket);
        CHECK((bed.receiver.HeldCount() == entry.held && bed.receiver.QueuedCount() == 0));
        for (usize call = 0; call < entry.queued; ++call) {
            bed.On<RpcCommands>(other.id)->SendStep(2);
            if (call % 16 == 15 || call + 1 == entry.queued) {
                (void)bed.Carry(FullPacket);
            }
        }

        REQUIRE(bed.receiver.QueuedCount() == entry.queued);
        const uint64 dropped = bed.Got(StatRpcRetried);
        for (uint32 again = 0; !entry.fits && again < 3; ++again) {
            failing.FailOnAttempt(1);
            CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Retry);
            CHECK(failing.Attempts() == 0);
            failing.DisableFailure();
        }

        CHECK(bed.Got(StatRpcRetried) == dropped + (entry.fits ? 0 : 3));
        if (!entry.fits) {
            bed.Run();
        }

        CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Accepted);
        CHECK(bed.receiver.QueuedCount() <= Most);
        bed.Run();
        CHECK(bed.server.Get(object.root).log.Size() == entry.held + 2);
        CHECK(bed.server.Get(other.root).log.Size() == entry.queued);
        CHECK((bed.violations == 0 && bed.floods == 0));
    }

    CHECK(logs.errors == 0);
}

// 작은 것이 하나도 없으면 큰 것이 있어도 첫 작은 것은 크기와 무관하게 받는다.
TEST(NetRpcLargeQueue_TheFirstSmallCallHasRoom) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    TestMessages messages(types.allocator);
    const auto object = bed.Add<RpcCommands>();
    bed.On<RpcCommands>(object.id)->SendPour({}, BytesOf(types.allocator, 60'000));
    SendMessages(bed, messages);
    CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Accepted);
    // 앞의 것이 늦어 뒤의 것이 붙잡힌다. 함께 풀면 상한보다 크지만 앞이 비었으므로 받는다.
    Array<WeakObjectRef<Object>> nulls(types.allocator);
    REQUIRE(nulls.TryResize(3'000));
    const auto call = [&](RpcPacket& packet) noexcept {
        bed.On<RpcCommands>(object.id)->SendCrowd(nulls);
        REQUIRE(bed.last.drop == NetRpcDrop::None);
        bed.sender.BeginPass(bed.now, &bed.client.stats);
        bed.Write(packet, FullPacket);
    };
    RpcPacket late;
    call(late);
    usize held = 0;
    RpcPacket refused;
    for (;;) {
        call(refused);
        if (bed.Read(refused) != NetFrameOutcome::Accepted) {
            break;
        }

        bed.Resolve(refused, true);
        REQUIRE(++held < NetRpcWindow - 1);
    }

    CHECK((held != 0 && bed.receiver.HeldCount() == held && bed.receiver.QueuedCount() == 1));
    CHECK(bed.Read(late) == NetFrameOutcome::Accepted);
    bed.Resolve(late, true);
    CHECK((bed.receiver.HeldCount() == 0 && bed.receiver.QueuedCount() == held + 2));
    // 이제는 차 있다.
    bed.Resolve(refused, false);
    RpcPacket again;
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    bed.Write(again, FullPacket);
    CHECK(bed.Read(again) == NetFrameOutcome::Retry);
    bed.Run();
    CHECK(bed.Read(again) == NetFrameOutcome::Accepted);
    bed.Resolve(again, true);
    bed.Run();
    const Array<int32>& log = bed.server.Get(object.root).log;
    CHECK((log.Size() == held + 3 && log[0] == 60'000 && log.Last() == 3'000));
    CHECK((bed.violations == 0 && bed.floods == 0));
}

TEST(NetRpcLargeQueue_NoClientObjectStarves) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    TestMessages messages(types.allocator);
    OnePerPass narrow(messages);
    constexpr uint32 Count = 6;
    RpcObject<RpcCommands> objects[Count];
    for (RpcObject<RpcCommands>& object : objects) {
        object = bed.Add<RpcCommands>();
    }

    const Array<uint8> bytes = BytesOf(types.allocator, 1'500);
    uint32 waited[Count]{};
    usize called[Count]{};
    const auto heard = [&](uint32 at) noexcept {
        return bed.server.Get(objects[at].root).log.Size();
    };
    for (uint32 pass = 0; pass < 60; ++pass) {
        usize before[Count]{};
        for (uint32 at = 0; at < Count; ++at) {
            before[at] = heard(at);
            if (called[at] - before[at] < 2 && pass % (at * 3 + 1) == 0) {
                bed.On<RpcCommands>(objects[at].id)->SendUpload(bytes);
                ++called[at];
            }
        }

        narrow.full = false;
        SendMessages(bed, narrow);
        if (messages.Count() != 0) {
            CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Accepted);
        }

        CHECK(messages.Count() == 0);
        bed.Run();
        for (uint32 at = 0; at < Count; ++at) {
            waited[at] = called[at] != before[at] && heard(at) == before[at] ? waited[at] + 1 : 0;
            CHECK(waited[at] < Count);
        }
    }
}

TEST(NetRpcLargeQueue_ClientSequencesWrap) {
    ReplicationTypes types;
    NetRpcSettings settings = Free;
    settings.maxPerSecond = 1.0e9;
    RpcBed bed(types, {.settings = settings});
    TestMessages messages(types.allocator);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    int32 next = 0;
    theirs.hook = [](RpcCommands& commands, int32 value, void* user) noexcept {
        auto& expected = *static_cast<int32*>(user);
        CHECK((value == expected || value == 1'500));
        ++expected;
        commands.log.Clear();
    };
    theirs.hookUser = &next;
    int32 calls = 0;
    const auto drain = [&]() noexcept {
        for (uint32 pass = 0; pass < 100 && bed.sender.PendingCalls() != 0; ++pass) {
            (void)bed.Carry(FullPacket);
            SendMessages(bed, messages);
            while (messages.Count() != 0) {
                CHECK(DeliverOne(bed, messages) == NetFrameOutcome::Accepted);
            }

            bed.Run();
        }

        bed.Run();
        CHECK((bed.sender.PendingCalls() == 0 && next == calls));
    };
    while (calls < 65'500) {
        for (uint32 one = 0; one < 100; ++one) {
            mine.SendStep(calls++);
        }

        bed.now += 20 * MsNs; // RPC 하나의 빈도는 초당 10,000번이다
        drain();
    }

    const Array<uint8> bytes = BytesOf(types.allocator, 1'500);
    for (uint32 round = 0; round < 20; ++round) {
        for (uint32 one = 0; one < 5; ++one) {
            if (one == 2) {
                mine.SendUpload(bytes);
                ++calls;
            } else {
                mine.SendStep(calls++);
            }
        }

        drain();
    }

    CHECK((bed.Got(StatRpcDuplicate) == 0 && bed.violations == 0 && bed.floods == 0));
}

} // namespace net_rpc_large_queue_tests_file
} // namespace rocks::net::test
