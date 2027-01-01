#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSocket.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Sync.h>

namespace rocks::net::test {
namespace net_memory_network_tests_file {
namespace {

constexpr usize SlotBytes = 64;

// 받을 자리 넷과 그 buffer다.
struct Inbox {
    Inbox() noexcept {
        for (usize index = 0; index < 4; ++index) {
            slots[index].buffer = Span<uint8>(buffers[index]);
        }
    }

    Span<NetReceiveSlot> Slots() noexcept {
        return Span<NetReceiveSlot>(slots);
    }

    uint8 buffers[4][SlotBytes] = {};
    NetReceiveSlot slots[4];
};

Result<NetSocket> OpenNode(NetMemoryNetwork& network, uint16 node = 0) noexcept {
    NetSocketDesc desc;
    desc.memoryNetwork = &network;
    desc.port = node;
    return NetSocket::TryOpen(desc);
}

bool SendByte(NetSocket& from, const NetAddress& to, uint8 value, NetStatBlock& stats) noexcept {
    const NetSendDatagram datagram{to, Span<const uint8>(&value, 1)};
    auto sent = from.TrySend(Span<const NetSendDatagram>(&datagram, 1), stats);
    return sent && sent.Value() == 1;
}

} // namespace

TEST(NetMemoryNetwork_DeliversInOrderWithSenderAndTime) {
    REQUIRE(TryRegisterNetSocketStats());
    NetMemoryNetwork network;
    CHECK(OpenNode(network).Error() == ErrorCode::NotReady);
    REQUIRE(network.TryInitialize({}));
    CHECK(network.TryInitialize({}).Error() == ErrorCode::AlreadyExists);
    auto first = OpenNode(network);
    auto second = OpenNode(network, 9);
    REQUIRE(first && second);
    CHECK(OpenNode(network, 9).Error() == ErrorCode::AlreadyExists);
    CHECK(second.Value().LocalAddress() == NetAddress::Memory(9));

    NetStatBlock sendStats;
    NetStatBlock receiveStats;
    REQUIRE(sendStats.TryInitialize(NetStatScope::Lane));
    REQUIRE(receiveStats.TryInitialize(NetStatScope::Lane));
    network.Advance(5);
    for (uint8 value = 1; value <= 5; ++value) {
        CHECK(SendByte(first.Value(), second.Value().LocalAddress(), value, sendStats));
    }

    Inbox inbox;
    auto received = second.Value().TryReceive(inbox.Slots(), receiveStats);
    REQUIRE(received && received.Value().count == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(inbox.slots[index].byteCount == 1);
        CHECK(inbox.slots[index].buffer[0] == index + 1);
        CHECK(inbox.slots[index].address == first.Value().LocalAddress());
        CHECK(inbox.slots[index].receiveTimeNs == network.NowNs());
    }

    received = second.Value().TryReceive(inbox.Slots(), receiveStats);
    CHECK(received && received.Value().count == 1);
    received = second.Value().TryReceive(inbox.Slots(), receiveStats);
    CHECK(received && received.Value().count == 0);
    CHECK(sendStats.Total(StatSocketSentDatagrams) == 5);
    CHECK(sendStats.Total(StatSocketSentBytes) == 5);
    CHECK(receiveStats.Total(StatSocketRecvDatagrams) == 5);
    CHECK(receiveStats.Total(StatSocketRecvBytes) == 5);
    // 회선의 양에는 datagram마다 IPv4와 UDP의 머리가 든다.
    CHECK(sendStats.Total(StatSocketSentWireBytes) == 5 + 5 * 28);
    CHECK(receiveStats.Total(StatSocketRecvWireBytes) == 5 + 5 * 28);
    CHECK(receiveStats.Distribution(StatSocketBatchSize).maximum == 4.0);
}

TEST(NetMemoryNetwork_DropsAreCounted) {
    REQUIRE(TryRegisterNetSocketStats());
    NetMemoryNetwork network;
    REQUIRE(network.TryInitialize({.queueBytes = 200}));
    auto sender = OpenNode(network);
    auto target = OpenNode(network);
    REQUIRE(sender && target);
    NetStatBlock sendStats;
    NetStatBlock receiveStats;
    REQUIRE(sendStats.TryInitialize(NetStatScope::Lane));
    REQUIRE(receiveStats.TryInitialize(NetStatScope::Lane));

    // 자리마다 65 byte로 세므로 셋이 들어가고 둘은 넘친다.
    for (uint8 value = 0; value < 5; ++value) {
        CHECK(SendByte(sender.Value(), target.Value().LocalAddress(), value, sendStats));
    }

    Inbox inbox;
    auto received = target.Value().TryReceive(inbox.Slots(), receiveStats);
    CHECK(received && received.Value().count == 3);
    CHECK(receiveStats.Total(StatSocketRecvOverflow) == 2);

    // 자리보다 긴 것은 버리고 뒤의 것을 받는다.
    uint8 large[SlotBytes + 1] = {};
    const NetSendDatagram tooLong{target.Value().LocalAddress(), Span<const uint8>(large)};
    CHECK(sender.Value().TrySend(Span<const NetSendDatagram>(&tooLong, 1), sendStats));
    CHECK(SendByte(sender.Value(), target.Value().LocalAddress(), 7, sendStats));
    received = target.Value().TryReceive(inbox.Slots(), receiveStats);
    CHECK(received && received.Value().count == 1 && inbox.slots[0].buffer[0] == 7);
    CHECK(receiveStats.Total(StatSocketRecvTruncated) == 1);

    // 없는 노드는 UDP처럼 사라지고, 다른 종류의 주소는 실패로 센다.
    CHECK(SendByte(sender.Value(), NetAddress::Memory(77), 1, sendStats));
    CHECK(sendStats.Total(StatSocketSendFailed) == 0);
    CHECK(SendByte(sender.Value(), NetAddress::Ipv4Loopback(80), 1, sendStats));
    CHECK(sendStats.Total(StatSocketSendFailed) == 1);
}

TEST(NetMemoryNetwork_WaitReportsReadableWakeAndTimeout) {
    REQUIRE(TryRegisterNetSocketStats());
    NetMemoryNetwork network;
    REQUIRE(network.TryInitialize({}));
    auto sender = OpenNode(network);
    auto target = OpenNode(network);
    REQUIRE(sender && target);
    NetStatBlock stats;
    NetSocket& socket = target.Value();

    auto waited = socket.TryWaitReadable(0);
    CHECK(waited && waited.Value() == NetWaitOutcome::TimedOut);
    socket.Wake();
    waited = socket.TryWaitReadable(platform::InfiniteTimeout);
    CHECK(waited && waited.Value() == NetWaitOutcome::Woken);
    waited = socket.TryWaitReadable(0);
    CHECK(waited && waited.Value() == NetWaitOutcome::TimedOut);

    CHECK(SendByte(sender.Value(), socket.LocalAddress(), 1, stats));
    waited = socket.TryWaitReadable(platform::InfiniteTimeout);
    CHECK(waited && waited.Value() == NetWaitOutcome::Readable);
}

TEST(NetMemoryNetwork_RebindMovesTheAddress) {
    REQUIRE(TryRegisterNetSocketStats());
    NetMemoryNetwork network;
    REQUIRE(network.TryInitialize({}));
    auto sender = OpenNode(network);
    auto target = OpenNode(network);
    REQUIRE(sender && target);
    NetStatBlock stats;
    const NetAddress before = target.Value().LocalAddress();
    CHECK(SendByte(sender.Value(), before, 1, stats));
    REQUIRE(target.Value().TryRebind());
    const NetAddress after = target.Value().LocalAddress();
    CHECK(!(after == before));

    // 옛 주소에 쌓인 것과 뒤늦게 온 것은 사라진다.
    CHECK(SendByte(sender.Value(), before, 2, stats));
    Inbox inbox;
    auto received = target.Value().TryReceive(inbox.Slots(), stats);
    CHECK(received && received.Value().count == 0);
    CHECK(SendByte(sender.Value(), after, 3, stats));
    received = target.Value().TryReceive(inbox.Slots(), stats);
    CHECK(received && received.Value().count == 1 && inbox.slots[0].buffer[0] == 3);

    // 옮긴 소켓 객체도 그대로 동작한다.
    NetSocket moved = Move(target.Value());
    CHECK(moved.LocalAddress() == after);
}

TEST(NetMemoryNetwork_BrokenSocketsFailUntilRebound) {
    REQUIRE(TryRegisterNetSocketStats());
    NetMemoryNetwork network;
    CHECK(!network.BreakSocket(NetAddress::Memory(1)));
    REQUIRE(network.TryInitialize({}));
    auto sender = OpenNode(network);
    auto target = OpenNode(network);
    REQUIRE(sender && target);
    CHECK(!network.BreakSocket(NetAddress::Memory(77)));
    CHECK(!network.BreakSocket(NetAddress::Ipv4Loopback(1)));
    REQUIRE(network.BreakSocket(target.Value().LocalAddress()));
    NetStatBlock stats;
    Inbox inbox;
    const NetAddress peer = sender.Value().LocalAddress();
    CHECK(target.Value().TryReceive(inbox.Slots(), stats).Error() == ErrorCode::IoError);
    CHECK(!SendByte(target.Value(), peer, 1, stats));
    // 기다리던 스레드도 안다. 다시 기다리면 영원히 모른다.
    CHECK(target.Value().TryWaitReadable(platform::InfiniteTimeout).Error() == ErrorCode::IoError);
    // 상대에게는 UDP처럼 보이지 않는다.
    CHECK(SendByte(sender.Value(), target.Value().LocalAddress(), 2, stats));

    REQUIRE(target.Value().TryRebind());
    CHECK(SendByte(target.Value(), peer, 3, stats));
    CHECK(SendByte(sender.Value(), target.Value().LocalAddress(), 4, stats));
    auto received = target.Value().TryReceive(inbox.Slots(), stats);
    CHECK((received && received.Value().count == 1 && inbox.slots[0].buffer[0] == 4));
}

TEST(NetMemoryNetwork_TimeOnlyMovesForward) {
    NetMemoryNetwork network;
    CHECK(network.NowNs() == 0);
    REQUIRE(network.TryInitialize({.startTimeNs = 100}));
    network.SetTime(50);
    CHECK(network.NowNs() == 100);
    network.Advance(25);
    CHECK(network.NowNs() == 125);
}

TEST(NetMemoryNetwork_OpenReportsAllocationFailure) {
    REQUIRE(TryRegisterNetSocketStats());
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    const ScopedNetAllocatorOverride scope(failing);
    bool finished = false;
    for (uint64 attempt = 1; attempt < 64 && !finished; ++attempt) {
        NetMemoryNetwork network;
        REQUIRE(network.TryInitialize({}));
        failing.FailOnAttempt(attempt);
        auto socket = OpenNode(network);
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK(finished == socket.IsOk());
        CHECK(finished || socket.Error() == ErrorCode::OutOfMemory);
        CHECK(OpenNode(network)); // 실패한 열기가 망을 망치지 않는다
    }

    CHECK(finished);
}

} // namespace net_memory_network_tests_file
} // namespace rocks::net::test
