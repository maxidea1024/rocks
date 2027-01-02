#include "../Private/NetRpcWire.h"
#include "NetRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Text/String.h>
#include <NetReplication/NetReplicationMessages.h>
#include <TestSupport/NFailAllocator.h>

// 클라이언트가 보내는 큰 인자다. frame이 아니라 제어 흐름의 메시지로
// 간다(Docs/Design/GameNetworking 8.17절).
namespace rocks::net::test {
namespace net_client_rpcs_large_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

// 큰 것을 이어서 부르는 시험은 byte의 빈도에 걸리지 않게 한다.
constexpr NetRpcSettings Free{.maxBytesPerSecond = 1.0e9};

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    for (usize at = 0; at < count; ++at) {
        bytes[at] = static_cast<uint8>(at * 7);
    }

    return bytes;
}

bool HasBytes(const RpcCommands& commands, usize count) noexcept {
    bool same = !commands.failed && commands.blob.Size() == count;
    for (usize at = 0; same && at < count; ++at) {
        same = commands.blob[at] == static_cast<uint8>(at * 7);
    }

    return same;
}

template <usize Count>
bool HasLog(const RpcCommands& commands, const int32 (&expected)[Count]) noexcept {
    bool same = commands.log.Size() == Count;
    for (usize at = 0; same && at < Count; ++at) {
        same = commands.log[at] == expected[at];
    }

    return same;
}

// bed의 메시지를 나른다.
struct Courier {
    Courier(RpcBed& target, Allocator& allocator) noexcept : bed(&target), messages(allocator) {
        messages.schemas = &bed->server;
    }

    // 새 송신 단계다. 메시지까지만 보낸다.
    void Send() noexcept {
        bed->sender.BeginPass(bed->now, &bed->client.stats);
        bed->sender.SendMessages(messages, &bed->client.stats);
    }

    // 가장 앞의 메시지를 서버가 읽는다. 받으면 확인까지 한다.
    NetFrameOutcome Deliver() noexcept {
        CHECK(messages.Count() != 0);
        const NetFrameOutcome outcome =
            bed->receiver.ReadMessage(bed->connection, messages.Front(), bed->now, bed->tick);
        if (outcome == NetFrameOutcome::Accepted) {
            bed->sender.OnMessageDelivered(messages.FrontSequence(), &bed->client.stats);
            messages.Pop();
        }

        return outcome;
    }

    // 남는 것이 없을 때까지 보내고 돌린다.
    void Drain() noexcept {
        for (uint32 pass = 0; pass < 100 && bed->sender.PendingCalls() != 0; ++pass) {
            (void)bed->Carry(TestLeadingBytes + 3 + NetGuaranteedContentBytes);
            Send();
            while (messages.Count() != 0) {
                CHECK(Deliver() == NetFrameOutcome::Accepted);
            }

            bed->Run();
        }

        bed->Run(); // 보낼 것이 없어도 받은 것이 대기열에 남아 있을 수 있다
        CHECK(bed->sender.PendingCalls() == 0);
    }

    RpcBed* bed;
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

// 앞의 것이 모두 확정돼야 가고, 뒤의 작은 것은 먼저 가서 기다린다. 도는 순서는 부른 순서다.
TEST(NetClientRpcsLarge_KeepTheOrder) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    Courier courier(bed, types.allocator);
    mine.SendStep(1);
    mine.SendUpload(BytesOf(types.allocator, 1'500));
    mine.SendStep(2);
    mine.SendUpload(BytesOf(types.allocator, 2'000));
    mine.SendStep(3);
    CHECK((bed.last.drop == NetRpcDrop::None && bed.sender.PendingCalls() == 5));
    CHECK(bed.sender.PendingBytes() > 3'500);

    courier.Send();
    CHECK(courier.messages.Count() == 0); // 앞에 확정되지 않은 것이 있다
    CHECK(bed.Carry() == 1);
    CHECK((bed.receiver.QueuedCount() == 1 && bed.receiver.HeldCount() == 2));
    courier.Send();
    courier.Send(); // 가는 중에는 다시 보내지 않는다
    CHECK((courier.messages.Count() == 1 && bed.Sent(StatRpcLarge) == 1));
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
    CHECK((bed.receiver.QueuedCount() == 3 && bed.receiver.HeldCount() == 1));
    bed.Run();
    CHECK((HasLog(theirs, {1, 1'500, 2}) && HasBytes(theirs, 1'500)));

    courier.Send();
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK((HasLog(theirs, {1, 1'500, 2, 2'000, 3}) && HasBytes(theirs, 2'000)));
    CHECK((bed.Sent(StatRpcLarge) == 2 && bed.Sent(StatRpcConfirmed) == 5));
    CHECK((bed.Sent(StatRpcResent) == 0 && bed.Got(StatRpcDuplicate) == 0));
    CHECK((bed.sender.PendingCalls() == 0 && bed.sender.PendingBytes() == 0));
    CHECK(bed.Carry() == 0);
}

// 메시지로 가는 것도 부른 때를 갖는다.
TEST(NetClientRpcsLarge_KeepTheirTime) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& theirs = bed.server.Get(object.root);
    RpcTime heard;
    theirs.hookUser = &heard;
    theirs.hook = [](RpcCommands&, int32, void* user) noexcept {
        const rocks::detail::RpcCall* call = rocks::detail::RpcScope::Current();
        REQUIRE(call != nullptr);
        *static_cast<RpcTime*>(user) = call->time;
    };
    const RpcTime called{.tick = 98, .fraction = 0.5F, .viewTick = 90, .viewFraction = 0.25F};
    bed.sender.SetTime(called);
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'500));
    bed.sender.SetTime({.tick = 99});
    Courier courier(bed, types.allocator);
    courier.Drain();
    CHECK((theirs.log.Size() == 1 && heard == called));
}

// 상한은 설정과 쌓을 수 있는 것의 절반 가운데 작은 것이다. 넘으면 부른 자리에서 안다.
TEST(NetClientRpcsLarge_SizesAreLimited) {
    ReplicationTypes types;
    struct Case {
        NetRpcSettings settings;
        usize fits;
        usize exceeds;
    };

    const Case cases[] = {
        {{.maxBytesPerSecond = 1.0e9}, 16'300, 16'400},
        {{.maxBytesPerSecond = 1.0e9, .maxLargeBytes = 5'000}, 4'900, 5'000},
        {{.maxBytesPerSecond = 1.0e9, .maxPendingBytes = 6'000}, 2'900, 3'000},
        {{.maxBytesPerSecond = 1.0e9, .maxLargeBytes = 10'000'000}, 60'000, 60'001},
        {{.maxBytesPerSecond = 1.0e9, .maxLargeBytes = 0}, 1'000, 1'200},
        // 패킷에 들어가는 것보다 작게 정해도 그만큼은 간다.
        {{.maxBytesPerSecond = 1.0e9, .maxLargeBytes = 10}, 1'000, 1'200},
    };
    for (const Case& test : cases) {
        RpcBed bed(types, {.settings = test.settings});
        const auto object = bed.Add<RpcCommands>();
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        mine.SendPour({}, BytesOf(types.allocator, test.exceeds));
        CHECK(bed.last.drop ==
              (test.exceeds > 60'000 ? NetRpcDrop::BadArgument : NetRpcDrop::TooLarge));
        CHECK((bed.sender.PendingCalls() == 0 && bed.sender.PendingBytes() == 0));
        mine.SendPour(WeakObjectRef<Object>(mine.Handle()), BytesOf(types.allocator, test.fits));
        CHECK(bed.last.drop == NetRpcDrop::None);
        mine.SendSpray(BytesOf(types.allocator, 1'500)); // 비신뢰는 패킷까지다
        CHECK(bed.last.drop == NetRpcDrop::TooLarge);
        Courier courier(bed, types.allocator);
        courier.Drain();
        const RpcCommands& theirs = bed.server.Get(object.root);
        CHECK((HasBytes(theirs, test.fits) && theirs.target == object.root.Handle()));
    }
}

// 흐름 하나의 64 KiB에는 들지 않고, 연결 전체의 상한에는 든다.
TEST(NetClientRpcsLarge_CountTowardTheConnection) {
    ReplicationTypes types;
    {
        RpcBed bed(types, {.settings = Free});
        const auto object = bed.Add<RpcCommands>();
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        for (uint32 call = 0; call < 6; ++call) {
            mine.SendPour({}, BytesOf(types.allocator, 16'000));
            CHECK(bed.last.drop == NetRpcDrop::None);
        }

        CHECK(bed.sender.PendingBytes() > NetClientRpcs::MaxStreamBytes);
        Courier courier(bed, types.allocator);
        courier.Drain();
        CHECK(bed.server.Get(object.root).log.Size() == 6);
    }

    RpcBed bed(types, {.settings = {.maxBytesPerSecond = 1.0e9, .maxPendingBytes = 40'000}});
    LogCounter logs(types.allocator);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendPour({}, BytesOf(types.allocator, 16'000));
    mine.SendPour({}, BytesOf(types.allocator, 16'000));
    CHECK((bed.last.drop == NetRpcDrop::None && !bed.sender.HasOverflowed()));
    mine.SendPour({}, BytesOf(types.allocator, 16'000));
    CHECK((bed.last.drop == NetRpcDrop::Disconnected && bed.sender.HasOverflowed()));
    CHECK(logs.errors == 1);
    Courier courier(bed, types.allocator);
    courier.Send(); // 닫을 연결로는 보내지 않는다
    CHECK(courier.messages.Count() == 0);
}

// 자리가 없으면 기다린다. 기다려도 들어갈 수 없는 것은 뒤를 막지 않는다.
TEST(NetClientRpcsLarge_WaitForRoom) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    Courier courier(bed, types.allocator);
    mine.SendUpload(BytesOf(types.allocator, 1'500));
    mine.SendStep(7);
    courier.messages.room.now = 1'000;
    courier.Send();
    CHECK((courier.messages.attempts == 0 && bed.sender.PendingCalls() == 2));
    courier.messages.room.now = NetMaxReliableMessageBytes;
    courier.messages.failure = ErrorCode::OutOfMemory;
    courier.Send();
    CHECK((courier.messages.attempts == 1 && bed.Sent(StatRpcLarge) == 0));
    courier.messages.failure = ErrorCode::None;
    courier.messages.room.largest = 0; // 닫는 중이다
    courier.Send();
    CHECK((courier.messages.attempts == 1 && logs.errors == 0));

    // 뒤의 것이 먼저 확정된 뒤에 보낼 수 없다고 안다.
    CHECK((bed.Carry() == 1 && bed.receiver.HeldCount() == 1));
    courier.messages.room.largest = 1'000;
    courier.Send();
    CHECK((courier.messages.attempts == 1 && logs.errors == 1));
    CHECK(text.View().Contains("RpcCommands::Upload"));
    CHECK((bed.SendDrops(NetRpcDrop::TooLarge) == 1 && theirs.log.IsEmpty()));
    CHECK((bed.Carry() == 1 && bed.sender.PendingBytes() == 0));
    bed.Run();
    CHECK((HasLog(theirs, {7}) && bed.Got(StatRpcEmpty) == 1));
    mine.SendStep(8);
    bed.Exchange();
    CHECK(HasLog(theirs, {7, 8}));
}

// 한 단계에 하나만 들어가도 모두 차례가 온다. 큰 것을 계속 부르는 객체가 있어도 그렇다.
TEST(NetClientRpcsLarge_ObjectsTakeTurns) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const RpcObject<RpcCommands> objects[] = {bed.Add<RpcCommands>(), bed.Add<RpcCommands>(),
                                              bed.Add<RpcCommands>()};
    for (const auto& object : objects) {
        bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'500));
    }

    Courier courier(bed, types.allocator);
    OneAtATime narrow(courier.messages);
    for (uint32 pass = 0; pass < 5; ++pass) {
        bed.On<RpcCommands>(objects[0].id)->SendUpload(BytesOf(types.allocator, 1'500));
        narrow.full = false;
        bed.sender.BeginPass(bed.now, &bed.client.stats);
        bed.sender.SendMessages(narrow, &bed.client.stats);
        CHECK(courier.messages.Count() == 1);
        CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
        bed.Run();
    }

    CHECK((bed.server.Get(objects[1].root).log.Size() == 1 &&
           bed.server.Get(objects[2].root).log.Size() == 1));
    courier.Drain();
    CHECK(bed.server.Get(objects[0].root).log.Size() == 6);
}

// 조각을 다시 보내는 동안 소유가 바뀔 수 있다. 상대의 잘못이 아니다.
TEST(NetClientRpcsLarge_OwnersMayChangeOnTheWay) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    Courier courier(bed, types.allocator);
    mine.SendUpload(BytesOf(types.allocator, 1'500));
    courier.Send();
    mine.SendUpload(BytesOf(types.allocator, 1'600)); // 아직 가지 않은 것은 버린다
    bed.Own(object.id, false);
    bed.Sync();
    REQUIRE(bed.server.replication.RpcPeerOf(bed.connection, object.id).roleConfirmed);
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
    CHECK((bed.violations == 0 && bed.ReceiveDrops(NetRpcDrop::NotOwner) == 1));
    (void)bed.Carry();
    CHECK(bed.SendDrops(NetRpcDrop::NotOwner) == 1);

    // 순번은 이어진다.
    bed.Own(object.id, true);
    bed.Sync();
    mine.SendUpload(BytesOf(types.allocator, 1'700));
    courier.Drain();
    CHECK(HasLog(theirs, {1'700}));
}

// 가는 중에 객체가 없어지거나 범위를 나갔다 온다.
TEST(NetClientRpcsLarge_ObjectsMayLeaveOnTheWay) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>({.filter = NetObjectFilter::OwnerOnly});
    Courier courier(bed, types.allocator);
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'500));
    courier.Send();
    bed.Own(object.id, false);
    bed.Sync();
    (void)bed.Carry(); // 이쪽 객체가 없어졌다
    CHECK(bed.sender.PendingCalls() == 0);
    bed.Own(object.id, true);
    bed.Sync();
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
    CHECK((bed.ReceiveDrops(NetRpcDrop::StaleEpoch) == 1 && bed.violations == 0));
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'600));
    courier.Send();
    bed.server.replication.Unregister(object.id);
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 1 && bed.violations == 0));
    bed.Sync();
    (void)bed.Carry();
    bed.Run();
    CHECK(bed.server.Get(object.root).log.IsEmpty());
}

// 닫은 뒤에 오는 확인은 아무 일도 하지 않는다.
TEST(NetClientRpcsLarge_ClosingForgetsThem) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>();
    Courier courier(bed, types.allocator);
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'500));
    courier.Send();
    bed.sender.Close(NetRpcDrop::Disconnected, &bed.client.stats);
    CHECK(bed.sender.PendingBytes() == 0);
    bed.sender.OnMessageDelivered(courier.messages.FrontSequence(), &bed.client.stats);
    CHECK((bed.Sent(StatRpcConfirmed) == 0 && bed.SendDrops(NetRpcDrop::Disconnected) == 1));
}

// 대기열이 차 있으면 다시 받는다. 순번을 쓰지 않으므로 잃지 않는다.
TEST(NetClientRpcsLarge_FullQueuesAskAgain) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<RpcCommands>();
    LogCounter logs(types.allocator);
    for (usize call = 0; call < NetServerRpcs::MaxQueuedCalls; ++call) {
        bed.On<RpcCommands>(other.id)->SendWave(1);
        (void)bed.Carry();
    }

    CHECK(bed.receiver.QueuedCount() == NetServerRpcs::MaxQueuedCalls);
    Courier courier(bed, types.allocator);
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'500));
    courier.Send();
    CHECK(courier.Deliver() == NetFrameOutcome::Retry);
    CHECK((courier.Deliver() == NetFrameOutcome::Retry && bed.Got(StatRpcRetried) == 2));
    bed.Run();
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {1'500}));
    CHECK((bed.violations == 0 && bed.floods == 0));
}

// 서버의 빈도에 걸린 것은 남는다. 큰 것은 빚을 지고 간다.
TEST(NetClientRpcsLarge_TheRateDelaysTheNext) {
    ReplicationTypes types;
    RpcBed bed(types); // 초당 8 KiB, 한꺼번에 16 KiB
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendPour({}, BytesOf(types.allocator, 16'000));
    CHECK(bed.last.drop == NetRpcDrop::None);
    mine.SendPour({}, BytesOf(types.allocator, 16'000));
    CHECK(bed.last.drop == NetRpcDrop::None); // 조금 남아 있어 빚을 진다
    mine.SendStep(1);
    CHECK(bed.last.drop == NetRpcDrop::Rate);
    Courier courier(bed, types.allocator);
    courier.Drain();
    CHECK((bed.server.Get(object.root).log.Size() == 2 && bed.floods == 0));
    bed.now += 2'500 * RpcBed::MsNs;
    mine.SendStep(1);
    CHECK(bed.last.drop == NetRpcDrop::None);
    courier.Drain();
    CHECK(HasLog(bed.server.Get(object.root), {16'000, 16'000, 1}));
}

// 정상으로 보낸 메시지를 조금씩 바꾼다.
struct Forged {
    explicit Forged(Allocator& allocator) noexcept : bytes(allocator) {
    }

    void Take(Span<const uint8> message) noexcept {
        NetBitReader reader(message);
        CHECK(reader.ReadBits(NetBitsPerByte) == NetRpcMessageKind);
        header = ReadRpcHeader(reader);
        item = ReadRpcMessage(reader, header.indexBits, 1U << 20U, nullptr);
        CHECK((!reader.HasFailed() && item.large && item.reliable && item.live));
        CHECK(bytes.TryResize(item.length / NetBitsPerByte + 1));
        for (uint32 bit = 0; bit < item.length; ++bit) {
            bytes[bit / 8] |= static_cast<uint8>((reader.ReadBool() ? 1U : 0U) << (bit % 8));
        }
    }

    // extra는 끝에 더할 byte의 수다. 음수면 그만큼 자른다.
    Array<uint8> Make(Allocator& allocator, int32 extra = 0) const noexcept {
        Array<uint8> message(allocator);
        CHECK(message.TryResize(NetRpcMaxLargeBytes + 256));
        NetBitWriter writer(Span<uint8>(message.Data(), message.Size()));
        WriteRpcMessage(writer, header, nullptr, item);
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
    Array<uint8> bytes;
};

// 형식이 틀린 것만 거절한다. 규칙을 어긴 것은 세고 받은 것으로 끝낸다.
TEST(NetClientRpcsLarge_ServersCheckEveryMessage) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>();
    Courier courier(bed, types.allocator);
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'500));
    courier.Send();
    Forged good(types.allocator);
    good.Take(courier.messages.Front());
    const auto read = [&](const auto& change, int32 extra = 0) noexcept {
        Forged changed(types.allocator);
        changed.header = good.header;
        changed.item = good.item;
        CHECK(changed.bytes.TryAppend(good.bytes.View()));
        change(changed);
        const Array<uint8> message = changed.Make(types.allocator, extra);
        return bed.receiver.ReadMessage(bed.connection, message.View(), bed.now, bed.tick);
    };
    const auto same = [](Forged&) noexcept {};
    CHECK(read(same, 1) == NetFrameOutcome::Rejected);
    CHECK(read(same, -1) == NetFrameOutcome::Rejected);
    CHECK(read(same, -1'400) == NetFrameOutcome::Rejected);
    CHECK(read([](Forged& it) noexcept { ++it.header.indexBits; }) == NetFrameOutcome::Rejected);
    CHECK(read([](Forged& it) noexcept { it.item.object = NetObjectId(0, 1); }) ==
          NetFrameOutcome::Rejected);
    CHECK(bed.receiver.ReadMessage(bed.connection, {}, bed.now, bed.tick) ==
          NetFrameOutcome::Rejected);
    {
        // 상한보다 긴 것은 읽어 보지 않는다.
        Forged huge(types.allocator);
        huge.header = good.header;
        huge.item = good.item;
        huge.item.length = NetRpcMaxLargeBits + 1;
        CHECK(huge.bytes.TryResize(NetRpcMaxLargeBytes + 1));
        const Array<uint8> message = huge.Make(types.allocator);
        CHECK(bed.receiver.ReadMessage(bed.connection, message.View(), bed.now, bed.tick) ==
              NetFrameOutcome::Rejected);
    }

    CHECK((bed.violations == 0 && bed.Got(StatRpcReceived) == 0));
    CHECK(read([](Forged& it) noexcept { it.header.worldEpoch ^= 1U; }) ==
          NetFrameOutcome::Accepted);
    CHECK((bed.Got(StatRpcEpochSkipped) == 1 && bed.Got(StatRpcReceived) == 0));
    CHECK(bed.receiver.ReadMessage(bed.connection + 1, courier.messages.Front(), bed.now,
                                   bed.tick) == NetFrameOutcome::Accepted);

    CHECK(read([](Forged& it) noexcept { ++it.item.stream; }) == NetFrameOutcome::Accepted);
    CHECK(bed.ReceiveDrops(NetRpcDrop::StaleEpoch) == 1);
    CHECK(read([](Forged& it) noexcept {
              it.item.object = NetObjectId(it.item.object.Index(),
                                           static_cast<uint8>(it.item.object.Generation() + 1));
          }) == NetFrameOutcome::Accepted);
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 1 && bed.violations == 0));

    // 순번이 다르면 앞이든 뒤든 위반이고, 아무것도 적지 않는다.
    uint32 violations = 0;
    for (const uint16 sequence : {uint16{1}, uint16{65'535}, uint16{64}, uint16{32'768}}) {
        CHECK(read([&](Forged& it) noexcept { it.item.sequence = sequence; }) ==
              NetFrameOutcome::Accepted);
        CHECK((bed.violations == ++violations && bed.lastRpc == "RpcCommands::Upload"));
    }

    CHECK((bed.receiver.HeldCount() == 0 && bed.receiver.QueuedCount() == 0));
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {1'500}));

    // 이미 받은 것을 다시 보내는 것도 위반이다. 메시지는 겹치지 않는다.
    CHECK((read(same) == NetFrameOutcome::Accepted && bed.violations == violations + 1));
    // 없는 RPC와 읽을 수 없는 인자는 순번을 쓴다. frame과 같다.
    CHECK(read([](Forged& it) noexcept {
              it.item.sequence = 1;
              it.item.number = 200;
          }) == NetFrameOutcome::Accepted);
    CHECK(read([](Forged& it) noexcept {
              it.item.sequence = 2;
              --it.item.length;
          }) == NetFrameOutcome::Accepted);
    CHECK((bed.violations == violations + 3 && bed.receiver.QueuedCount() == 0));
    CHECK(read([](Forged& it) noexcept { it.item.sequence = 3; }) == NetFrameOutcome::Accepted);
    CHECK((bed.violations == violations + 3 && bed.receiver.QueuedCount() == 1));
}

// 시작 전의 메시지와, 위반으로 닫힌 뒤의 메시지다.
TEST(NetClientRpcsLarge_StoppedConnectionsAreNotRead) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = Free});
    const auto object = bed.Add<RpcCommands>();
    Courier courier(bed, types.allocator);
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'500));
    courier.Send();
    Forged wrong(types.allocator);
    wrong.Take(courier.messages.Front());
    wrong.item.sequence = 9;
    const Array<uint8> message = wrong.Make(types.allocator);
    bed.allowedViolations = 0;
    CHECK(bed.receiver.ReadMessage(bed.connection, message.View(), bed.now, bed.tick) ==
          NetFrameOutcome::Accepted);
    CHECK((bed.violations == 1 && bed.gone));
    CHECK(courier.Deliver() == NetFrameOutcome::Accepted); // 읽지 않는다
    CHECK((bed.Got(StatRpcReceived) == 1 && bed.receiver.QueuedCount() == 0));

    RpcBed early(types, {.settings = Free, .started = false});
    const auto waiting = early.Add<RpcCommands>();
    Courier held(early, types.allocator);
    early.On<RpcCommands>(waiting.id)->SendUpload(BytesOf(types.allocator, 1'500));
    held.Send(); // 시작 전에는 쥐고만 있는다
    CHECK((held.messages.Count() == 0 && early.last.drop == NetRpcDrop::None));
    early.sender.SetStarted();
    held.Send(); // 서버는 아직 시작시키지 않았다
    CHECK(held.Deliver() == NetFrameOutcome::Accepted);
    CHECK((early.violations == 1 && early.ReceiveDrops(NetRpcDrop::NotStarted) == 1));
}

// 할당마다 실패시킨다. 부른 자리에서 알거나, 다음에 이어 간다. 한 번씩만 돈다.
TEST(NetClientRpcsLarge_RetryWithoutMemory) {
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
            RpcBed bed(types, {.settings = Free});
            const auto object = bed.Add<RpcCommands>();
            RpcCommands& mine = *bed.On<RpcCommands>(object.id);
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
            mine.SendUpload(bytes);
            disarm(Step::Call);
            if (step == Step::Call && !finished) {
                CHECK((bed.last.drop == NetRpcDrop::NoMemory && bed.sender.PendingCalls() == 0));
                ++failures;
                continue;
            }

            CHECK(bed.last.drop == NetRpcDrop::None);
            mine.SendStep(1);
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
            const NetFrameOutcome outcome = courier.Deliver();
            disarm(Step::Read);
            if (step == Step::Read && !finished) {
                CHECK(outcome == NetFrameOutcome::Retry);
                ++failures;
                CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
            }

            bed.Exchange();
            CHECK(HasLog(bed.server.Get(object.root), {1'500, 1}));
            CHECK((bed.violations == 0 && bed.sender.PendingCalls() == 0));
        }

        // 보낼 때는 메시지의 순번을 적을 자리만 잡는다. 메시지는 인자를 쓴 자리에 만든다.
        CHECK((finished && failures >= (step == Step::Send ? 1U : 2U)));
        CHECK((cuts != 0) == (step == Step::Send));
    }
}

// 메시지의 bit를 아무렇게나 바꾼다. 받는 쪽은 상한 안에서 멀쩡하고, 남의 객체에서 돌지 않는다.
TEST(NetClientRpcsLarge_ChangedBitsAreHarmless) {
    ReplicationTypes types;
    RandomStream random(0x4C41'5247);
    uint32 rejected = 0;
    uint32 accepted = 0;
    for (uint32 round = 0; round < 30; ++round) {
        RpcBed bed(types, {.settings = Free});
        const auto object = bed.Add<RpcCommands>();
        const auto other = bed.Add<RpcCommands>({.owned = false});
        Courier courier(bed, types.allocator);
        bed.On<RpcCommands>(object.id)->SendPour(WeakObjectRef<Object>(object.root.Handle()),
                                                 BytesOf(types.allocator, 1'200));
        courier.Send();
        const Span<const uint8> message = courier.messages.Front();
        for (uint32 turn = 0; turn < 100 && !bed.gone; ++turn) {
            Array<uint8> bytes(types.allocator);
            CHECK(bytes.TryAppend(message));
            // 앞쪽의 머리를 더 자주 바꾼다. 종류는 그대로 둔다.
            for (uint32 flips = random.NextUInt32Below(4) + 1; flips != 0; --flips) {
                const auto bits = static_cast<uint32>(bytes.Size() * 8);
                const uint32 bit = random.NextUInt32Below(2) == 0
                                       ? 8 + random.NextUInt32Below(120)
                                       : 8 + random.NextUInt32Below(bits - 8);
                bytes[bit / 8] = static_cast<uint8>(bytes[bit / 8] ^ (1U << (bit % 8)));
            }

            if (random.NextUInt32Below(8) == 0) {
                CHECK(
                    bytes.TryResize(1 + random.NextUInt32Below(static_cast<uint32>(bytes.Size()))));
            }

            const NetFrameOutcome outcome =
                bed.receiver.ReadMessage(bed.connection, bytes.View(), bed.now, bed.tick);
            ++(outcome == NetFrameOutcome::Rejected ? rejected : accepted);
            CHECK(outcome != NetFrameOutcome::Retry);
            CHECK(bed.receiver.HeldCount() == 0);
            bed.Run();
        }

        CHECK(bed.server.Get(other.root).log.IsEmpty());
    }

    CHECK((rejected > 100 && accepted > 100));
}

// 잃고 늦어져도, 큰 것과 작은 것을 섞어도 부른 순서로 한 번씩 돈다.
TEST(NetClientRpcsLarge_RandomTrafficKeepsTheOrder) {
    ReplicationTypes types;
    for (uint32 seed = 1; seed <= 12; ++seed) {
        RandomStream random(seed * 6'151);
        RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
        const RpcObject<RpcCommands> objects[] = {bed.Add<RpcCommands>(), bed.Add<RpcCommands>()};
        Array<int32> called[] = {Array<int32>(types.allocator), Array<int32>(types.allocator)};
        Courier courier(bed, types.allocator);
        int32 next = 0;
        for (uint32 round = 0; round < 300; ++round) {
            const usize which = random.NextUInt32Below(2);
            RpcCommands& mine = *bed.On<RpcCommands>(objects[which].id);
            const uint32 kind = random.NextUInt32Below(6);
            if (kind < 2 && round < 250) {
                const int32 size = 1'200 + next++ % 800;
                mine.SendUpload(BytesOf(types.allocator, static_cast<usize>(size)));
                CHECK(called[which].TryPushBack(size));
                CHECK(bed.last.drop == NetRpcDrop::None);
            } else if (kind < 5 && round < 250) {
                mine.SendStep(next % 1'000);
                CHECK(called[which].TryPushBack(next++ % 1'000));
                CHECK(bed.last.drop == NetRpcDrop::None);
            }

            bed.sender.BeginPass(bed.now, &bed.client.stats);
            courier.messages.room.now =
                random.NextUInt32Below(3) == 0 ? 1'000 : NetMaxReliableMessageBytes;
            bed.sender.SendMessages(courier.messages, &bed.client.stats);
            RpcPacket packet;
            bed.Write(packet);
            if (packet.bytes != 0) {
                const bool arrives = random.NextUInt32Below(4) != 0;
                if (arrives) {
                    CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
                }

                // 도착했어도 확인이 사라질 수 있다.
                bed.Resolve(packet, arrives && random.NextUInt32Below(4) != 0);
            }

            if (courier.messages.Count() != 0 && random.NextUInt32Below(3) == 0) {
                CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
            }

            bed.Run();
        }

        courier.messages.room.now = NetMaxReliableMessageBytes;
        while (courier.messages.Count() != 0) {
            CHECK(courier.Deliver() == NetFrameOutcome::Accepted);
        }

        courier.Drain();
        for (usize which = 0; which < 2; ++which) {
            const RpcCommands& theirs = bed.server.Get(objects[which].root);
            REQUIRE(theirs.log.Size() == called[which].Size());
            for (usize at = 0; at < called[which].Size(); ++at) {
                CHECK(theirs.log[at] == called[which][at]);
            }
        }

        CHECK((bed.violations == 0 && bed.Sent(StatRpcLarge) > 20));
    }
}

} // namespace net_client_rpcs_large_tests_file
} // namespace rocks::net::test
