#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetReliableChannel.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net::test {
namespace net_reliable_channel_tests_file {
namespace {

Array<uint8> MakeMessage(uint32 number, usize byteCount) noexcept {
    Array<uint8> bytes(NetAllocator());
    if (bytes.TryResize(byteCount)) {
        for (usize index = 0; index < byteCount; ++index) {
            bytes[index] = static_cast<uint8>(number * 31 + index + index / 251);
        }
    }

    return bytes;
}

bool IsMessage(Span<const uint8> bytes, uint32 number, usize byteCount) noexcept {
    if (bytes.Size() != byteCount) {
        return false;
    }

    for (usize index = 0; index < byteCount; ++index) {
        if (bytes[index] != static_cast<uint8>(number * 31 + index + index / 251)) {
            return false;
        }
    }

    return true;
}

// 결말을 기다리는 패킷이다.
struct InFlight {
    explicit InFlight(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<NetPacketItem> items;
    bool arrives = false;
};

// 보내는 쪽과 받는 쪽이다. 패킷은 바로 닿고, 그 결말은 delay개 뒤의 패킷을 보낼 때 돌아온다.
struct Link {
    bool Start(const NetReliableDesc& desc = {}) noexcept {
        return TryRegisterNetTransportStats() && stats.TryInitialize(NetStatScope::Connection) &&
               sender.TryInitialize(desc) && receiver.TryInitialize({});
    }

    // 패킷 하나를 채워 보낸다. 실은 조각 수를 돌려준다. arrives가 거짓이면 사라진다.
    uint32 SendPacket(bool arrives) noexcept {
        uint8 bytes[NetMaxBodyBytes] = {};
        NetPacketWriter packet(Span<uint8>(bytes), NetMaxPacketItems);
        while (sender.WriteNext(packet, stats)) {
        }

        if (arrives) {
            NetFrameReader frames(packet.Body());
            NetFrameView frame;
            while (frames.Next(frame)) {
                NetBitReader content(frame.content);
                accepted = accepted && receiver.Receive(content) == NetReliableOutcome::Accepted;
            }
        }

        InFlight entry(NetAllocator());
        entry.arrives = arrives;
        accepted = accepted && entry.items.TryAppend(packet.Items());
        accepted = accepted && inFlight.TryPushBack(Move(entry));
        while (inFlight.Size() > delay) {
            ResolveOldest();
        }

        return static_cast<uint32>(packet.Items().Size());
    }

    void ResolveOldest() noexcept {
        for (const NetPacketItem& item : inFlight[0].items) {
            confirmed += sender.OnFragmentFate(item, inFlight[0].arrives);
        }

        (void)inFlight.TryRemoveAt(0);
    }

    // 떠 있는 것의 결말을 모두 돌려준다.
    void Settle() noexcept {
        while (!inFlight.IsEmpty()) {
            ResolveOldest();
        }
    }

    NetReliableChannel sender;
    NetReliableChannel receiver;
    NetStatBlock stats;
    Array<InFlight> inFlight{NetAllocator()};
    usize delay = 0;
    uint32 confirmed = 0;
    bool accepted = true;
};

Array<uint8> TakeReady(NetReliableChannel& channel) noexcept {
    Array<uint8> bytes(NetAllocator());
    CHECK(bytes.TryAppend(channel.PeekReady()));
    if (!bytes.IsEmpty()) {
        channel.PopReady();
    }

    return bytes;
}

struct Fragment {
    uint32 sequence = 0;
    uint32 index = 0;
    uint32 count = 1;
    usize byteCount = 1;
    bool split = false;
    bool secret = false;
};

NetReliableOutcome Deliver(NetReliableChannel& receiver, const Fragment& fragment) noexcept {
    uint8 bytes[NetMaxBodyBytes] = {};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBits(fragment.sequence, 10);
    writer.WriteBool(fragment.secret);
    writer.WriteBool(fragment.split);
    if (fragment.split) {
        writer.WriteBits(fragment.index, 8);
        writer.WriteBits(fragment.count - 1, 8);
    }

    writer.AlignToByte();
    for (usize index = 0; index < fragment.byteCount; ++index) {
        writer.WriteBits(7, 8);
    }

    NetBitReader reader(writer.View());
    return receiver.Receive(reader);
}

} // namespace

TEST(NetReliable_SizesAroundTheFragmentArriveIntact) {
    Link link;
    REQUIRE(link.Start());
    const usize sizes[] = {1,
                           NetReliableFragmentBytes - 1,
                           NetReliableFragmentBytes,
                           NetReliableFragmentBytes + 1,
                           NetReliableFragmentBytes * 3,
                           NetMaxReliableMessageBytes};
    uint32 number = 0;
    for (const usize size : sizes) {
        auto sequence = link.sender.TryQueue(MakeMessage(number, size).View());
        REQUIRE(sequence);
        CHECK(sequence.Value() == number);
        while (link.sender.HasPending()) {
            REQUIRE(link.SendPacket(true) != 0);
        }

        const Array<uint8> message = TakeReady(link.receiver);
        CHECK(IsMessage(message.View(), number, size));
        CHECK(TakeReady(link.receiver).IsEmpty());
        ++number;
    }

    CHECK(link.accepted && link.confirmed == number);
    CHECK(link.sender.QueuedBytes() == 0 && link.receiver.HeldCount() == 0);
}

TEST(NetReliable_RejectsSizesItCannotCarry) {
    Link link;
    REQUIRE(link.Start({.window = 4, .maxMessageBytes = 100, .maxQueuedBytes = 400}));
    CHECK(link.sender.TryQueue({}).Error() == ErrorCode::InvalidArgument);
    CHECK(link.sender.TryQueue(MakeMessage(0, 101).View()).Error() == ErrorCode::InvalidArgument);
    CHECK(link.sender.TryQueue(MakeMessage(0, 100).View()));
    CHECK(link.sender.TryQueue(MakeMessage(1, 100).View()));
    CHECK(link.sender.TryQueue(MakeMessage(2, 100).View()).Error() == ErrorCode::CapacityExceeded);
    NetReliableChannel other;
    CHECK(other.TryInitialize({.window = 0}).Error() == ErrorCode::InvalidArgument);
    CHECK(other.TryInitialize({.window = 3}).Error() == ErrorCode::InvalidArgument);
    CHECK(other.TryInitialize({.window = NetReliableWindow * 2}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(other.TryInitialize({.maxMessageBytes = NetMaxReliableMessageBytes + 1}).Error() ==
          ErrorCode::InvalidArgument);
}

// 미룰 수 있는 메시지는 대기열의 절반까지만 채운다.
TEST(NetReliable_RoomLeavesHalfTheQueue) {
    constexpr usize Queue = 4000;
    constexpr usize Half = Queue / 2 - NetReliableMessageCost;
    Link link;
    REQUIRE(link.Start({.maxMessageBytes = 3000, .maxQueuedBytes = Queue}));
    CHECK((link.sender.Room().now == Half && link.sender.Room().largest == Half));
    REQUIRE(link.sender.TryQueue(MakeMessage(0, 500).View()));
    CHECK(link.sender.Room().now == Half - 500 - NetReliableMessageCost);
    REQUIRE(link.sender.TryQueue(MakeMessage(1, link.sender.Room().now).View()));
    CHECK((link.sender.Room().now == 0 && link.sender.Room().largest == Half));
    // 미룰 수 없는 메시지는 나머지 절반을 쓴다.
    REQUIRE(link.sender.TryQueue(MakeMessage(2, 1900).View()));
    CHECK(link.sender.Room().now == 0);

    for (uint32 packet = 0; packet < 12; ++packet) {
        (void)link.SendPacket(true);
    }

    while (!link.inFlight.IsEmpty()) {
        link.ResolveOldest();
    }

    CHECK((link.accepted && link.sender.QueuedBytes() == 0));
    CHECK(link.sender.Room().now == Half);

    Link small;
    REQUIRE(small.Start({.maxMessageBytes = 100, .maxQueuedBytes = Queue}));
    CHECK((small.sender.Room().now == 100 && small.sender.Room().largest == 100));
}

TEST(NetReliable_OnlyLostFragmentsAreSentAgain) {
    Link link;
    REQUIRE(link.Start());
    REQUIRE(link.sender.TryQueue(MakeMessage(0, NetReliableFragmentBytes * 10).View()));
    // 앞의 조각 셋을 잃는다. 다시 보내는 것은 그 셋뿐이다.
    link.delay = 100;
    for (uint32 packet = 0; packet < 10; ++packet) {
        CHECK(link.SendPacket(packet >= 3) == 1);
    }

    CHECK(link.stats.Total(StatReliableSent) == 10 && !link.sender.HasPending());
    link.Settle();
    for (uint32 packet = 0; packet < 3; ++packet) {
        CHECK(link.SendPacket(true) == 1);
    }

    CHECK(!link.sender.HasPending());
    link.Settle();

    CHECK(link.stats.Total(StatReliableSent) == 10);
    CHECK(link.stats.Total(StatReliableResent) == 3);
    CHECK(IsMessage(TakeReady(link.receiver).View(), 0, NetReliableFragmentBytes * 10));
    CHECK(link.confirmed == 1);
}

TEST(NetReliable_ConfirmsInTheOrderSent) {
    // 뒤의 것이 먼저 도착해도 앞의 것을 기다린다. 받는 쪽도 그때까지 처리하지 못한다.
    Link link;
    REQUIRE(link.Start());
    link.delay = 100;
    for (uint32 number = 0; number < 3; ++number) {
        REQUIRE(link.sender.TryQueue(MakeMessage(number, NetReliableFragmentBytes).View()));
        CHECK(link.SendPacket(number != 0) == 1);
    }

    CHECK(TakeReady(link.receiver).IsEmpty());
    link.Settle();
    CHECK((link.confirmed == 0 && link.sender.OldestUnconfirmed() == 0));
    CHECK(link.SendPacket(true) == 1);
    link.Settle();
    CHECK((link.confirmed == 3 && link.sender.OldestUnconfirmed() == 3));

    // 빼지 않은 메시지는 그대로 있다.
    for (uint32 number = 0; number < 3; ++number) {
        CHECK(IsMessage(link.receiver.PeekReady(), number, NetReliableFragmentBytes));
        CHECK(IsMessage(TakeReady(link.receiver).View(), number, NetReliableFragmentBytes));
    }

    CHECK((link.receiver.PeekReady().IsEmpty() && link.accepted));
}

TEST(NetReliable_OrderSurvivesHeavyLossAcrossManyWindows) {
    Link link;
    REQUIRE(link.Start());
    // 여러 패킷이 떠 있는 채로 결말이 섞여 돌아온다.
    link.delay = 12;
    constexpr uint32 MessageCount = 3000; // 순번의 하위 bit가 두 바퀴 넘게 돈다
    const auto sizeOf = [](uint32 number) noexcept {
        return usize{1} + number * 37 % 200 + (number % 97 == 0 ? 5000 : 0);
    };
    uint32 queued = 0;
    uint32 received = 0;
    uint32 random = static_cast<uint32>(rocks::test::CurrentSeed()) | 1U;
    for (uint32 pass = 0; pass < 100'000 && received < MessageCount; ++pass) {
        while (queued < MessageCount && queued < received + 600) {
            REQUIRE(link.sender.TryQueue(MakeMessage(queued, sizeOf(queued)).View()));
            ++queued;
        }

        random = random * 1'664'525U + 1'013'904'223U;
        (void)link.SendPacket((random >> 16) % 10 >= 4);
        for (;;) {
            const Array<uint8> message = TakeReady(link.receiver);
            if (message.IsEmpty()) {
                break;
            }

            REQUIRE(IsMessage(message.View(), received, sizeOf(received)));
            ++received;
        }
    }

    CHECK(received == MessageCount && link.accepted);
    link.Settle();
    while (link.sender.HasPending()) {
        (void)link.SendPacket(true);
        link.Settle();
    }

    CHECK(link.confirmed == MessageCount && link.sender.QueuedBytes() == 0);
}

TEST(NetReliable_WindowsHoldBackNewMessages) {
    Link link;
    REQUIRE(link.Start({.window = 4}));
    for (uint32 index = 0; index < 6; ++index) {
        REQUIRE(link.sender.TryQueue(MakeMessage(index, 10).View()));
    }

    CHECK(link.sender.IsWindowFull());
    CHECK(link.SendPacket(true) == 4);
    CHECK(!link.sender.IsWindowFull() && link.SendPacket(true) == 2);

    // 크기 창은 512 KiB다. 가장 큰 메시지 둘까지만 함께 나간다.
    Link large;
    REQUIRE(large.Start({.maxQueuedBytes = usize{4} << 20}));
    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(large.sender.TryQueue(MakeMessage(index, NetMaxReliableMessageBytes).View()));
    }

    CHECK(large.sender.IsWindowFull());
    // 첫 조각을 잃으면 둘째 메시지가 모두 도착해도 셋째는 시작하지 않는다.
    large.delay = 1000;
    CHECK(large.SendPacket(false) == 1);
    for (uint32 packet = 0; packet < 511; ++packet) {
        CHECK(large.SendPacket(true) == 1);
    }

    CHECK(!large.sender.HasPending());
    large.Settle();
    CHECK(large.confirmed == 0 && large.sender.IsWindowFull());
    CHECK(large.SendPacket(true) == 1);
    large.Settle();
    CHECK(large.confirmed == 2 && !large.sender.IsWindowFull() && large.accepted);
}

TEST(NetReliable_InvalidFragmentsAreRejected) {
    constexpr NetReliableOutcome Invalid = NetReliableOutcome::Invalid;
    constexpr NetReliableOutcome Accepted = NetReliableOutcome::Accepted;
    NetReliableChannel receiver;
    REQUIRE(receiver.TryInitialize({}));
    NetBitReader empty;
    CHECK(receiver.Receive(empty) == Invalid);
    CHECK(Deliver(receiver, {.byteCount = 0}) == Invalid);
    CHECK(Deliver(receiver, {.byteCount = NetReliableFragmentBytes + 1}) == Invalid);
    // 나눴다면서 하나이거나, 번호가 총수를 넘거나, 가운데 조각이 짧다.
    CHECK(Deliver(receiver, {.count = 1, .split = true}) == Invalid);
    CHECK(Deliver(receiver, {.index = 2, .count = 2, .split = true}) == Invalid);
    CHECK(Deliver(receiver,
                  {.index = 2, .count = 2, .byteCount = NetReliableFragmentBytes, .split = true}) ==
          Invalid);
    CHECK(Deliver(receiver, {.index = 0, .count = 2, .byteCount = 10, .split = true}) == Invalid);
    // 창 밖이다. 바로 앞은 이미 전달한 것으로 본다.
    CHECK(Deliver(receiver, {.sequence = NetReliableWindow}) == Invalid);
    CHECK(Deliver(receiver, {.sequence = 1023}) == Accepted);
    CHECK(Deliver(receiver, {.sequence = NetReliableWindow - 1}) == Accepted);
    // 앞 조각과 총수가 다르다.
    CHECK(Deliver(receiver, {.index = 1, .count = 2, .split = true}) == Accepted);
    CHECK(Deliver(receiver, {.index = 2, .count = 3, .split = true}) == Invalid);
    CHECK(TakeReady(receiver).IsEmpty());
    CHECK(Deliver(receiver, {.count = 2, .byteCount = NetReliableFragmentBytes, .split = true}) ==
          Accepted);
    CHECK(TakeReady(receiver).Size() == NetReliableFragmentBytes + 1);

    // 받을 크기를 줄이면 총수만 보고도 거절한다.
    receiver.SetReceiveLimits(4096, 8);
    CHECK(Deliver(receiver, {.sequence = 1, .index = 4, .count = 5, .split = true}) == Invalid);
    CHECK(Deliver(receiver, {.sequence = 1, .index = 3, .count = 4, .split = true}) == Accepted);
    // 다음 순번이 1이므로 8까지만 붙잡는다.
    CHECK(Deliver(receiver, {.sequence = 8}) == Accepted);
    CHECK(Deliver(receiver, {.sequence = 9}) == Invalid);
}

TEST(NetReliable_SecretMarkTravelsWithEveryFragment) {
    Link link;
    REQUIRE(link.Start());
    constexpr usize Large = NetReliableFragmentBytes * 3;
    REQUIRE(link.sender.TryQueue(MakeMessage(0, Large).View(), {.isSecret = true}));
    REQUIRE(link.sender.TryQueue(MakeMessage(1, 10).View()));
    CHECK(!link.receiver.IsReadySecret());
    // 첫 패킷은 사라진다. 다시 보낸 조각에도 표시가 있어야 받는다.
    for (uint32 index = 0; link.sender.HasPending() || index == 0; ++index) {
        (void)link.SendPacket(index != 0);
        REQUIRE(index < 20);
    }

    CHECK(link.accepted && link.receiver.IsReadySecret());
    CHECK(TakeReady(link.receiver).Size() == Large);
    CHECK(!link.receiver.IsReadySecret());
    CHECK(TakeReady(link.receiver).Size() == 10);
    CHECK(!link.receiver.IsReadySecret());

    // 조각마다 표시가 다르면 받지 않는다.
    for (const bool first : {false, true}) {
        NetReliableChannel receiver;
        REQUIRE(receiver.TryInitialize({}));
        CHECK(Deliver(receiver, {.index = 1, .count = 2, .split = true, .secret = first}) ==
              NetReliableOutcome::Accepted);
        CHECK(!receiver.IsReadySecret());
        CHECK(Deliver(receiver, {.count = 2,
                                 .byteCount = NetReliableFragmentBytes,
                                 .split = true,
                                 .secret = !first}) == NetReliableOutcome::Invalid);
    }
}

TEST(NetReliable_ReceiverMemoryIsBounded) {
    NetReliableChannel receiver;
    REQUIRE(receiver.TryInitialize({}));
    // 조각 하나로 256 KiB를 잡게 하는 짓은 두 번까지다.
    CHECK(Deliver(receiver, {.sequence = 1, .index = 255, .count = 256, .split = true}) ==
          NetReliableOutcome::Accepted);
    CHECK(Deliver(receiver, {.sequence = 2, .index = 255, .count = 256, .split = true}) ==
          NetReliableOutcome::Accepted);
    CHECK(Deliver(receiver, {.sequence = 3}) == NetReliableOutcome::Invalid);
    CHECK(receiver.HeldCount() == 2);
}

} // namespace net_reliable_channel_tests_file
} // namespace rocks::net::test
