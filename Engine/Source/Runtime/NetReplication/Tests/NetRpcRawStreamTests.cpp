#include "../Private/NetRpcWire.h"
#include "NetRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetRpcRawStream.h>

// 상태를 풀지 않는 부하 봇이 부르는 RPC다(Docs/Design/GameNetworking 7.58절). 서버는 진짜
// 클라이언트의 것과 같이 받는다.
namespace rocks::net::test {
namespace net_rpc_raw_stream_tests_file {

using namespace reflection_fixture;

// 객체 하나와 그것을 부르는 흐름이다. 패킷의 번호는 쓰지 않는다.
struct RawBed {
    RawBed() noexcept : object(bed.Add<RpcCommands>()) {
        const NetRpcPeer peer = bed.server.replication.RpcPeerOf(bed.connection, object.id);
        CHECK((peer.owned && peer.roleConfirmed));
        target.object = object.id;
        target.stream = peer.stream;
        target.worldEpoch = bed.server.replication.WorldEpoch();
        target.indexBits = bed.server.replication.IndexBits();
        target.type =
            bed.server.replication.Table().At(bed.server.replication.Parts(object.id)[0].schema);
        stream.Open(target);
    }

    uint32 Number(StringView name) const noexcept {
        const Span<const NetRpcSchema> rpcs = target.type->Rpcs();
        for (uint32 rpc = 0; rpc < rpcs.Size(); ++rpc) {
            if (rpcs[rpc].fullName.View() == name) {
                return rpc;
            }
        }

        CHECK(false);
        return 0;
    }

    Result<void> Call(uint32 rpc, int32 value) noexcept {
        const void* const arguments[] = {&value};
        return stream.TryCall(rpc, arguments);
    }

    // 패킷 하나를 만든다. 실은 RPC frame이 없으면 거짓이다.
    bool Write(RpcPacket& packet, usize capacity = TestPacketBytes,
               usize ledgerItems = TestLedgerItems) noexcept {
        NetPacketWriter writer(Span<uint8>(packet.body, capacity), ledgerItems);
        packet.more = stream.WriteFrames(writer);
        packet.bytes = writer.FrameCount() == 0 ? 0 : writer.Body().Size();
        packet.itemCount = 0;
        for (const NetPacketItem& item : writer.Items()) {
            packet.items[packet.itemCount++] = item;
        }

        return packet.bytes != 0;
    }

    void Resolve(const RpcPacket& packet, bool delivered) noexcept {
        NetPacketFate fate;
        fate.delivered = delivered;
        fate.eliciting = true;
        fate.items = Span<const NetPacketItem>(packet.items, packet.itemCount);
        stream.OnPacketFate(fate);
    }

    void Deliver(RpcPacket& packet) noexcept {
        CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
        Resolve(packet, true);
    }

    bool Ran(usize count) noexcept {
        bed.Run();
        const RpcCommands& theirs = bed.server.Get(object.root);
        bool same = theirs.log.Size() == count;
        for (usize at = 0; same && at < count; ++at) {
            same = theirs.log[at] == static_cast<int32>(at);
        }

        return same;
    }

    ReplicationTypes types;
    RpcBed bed{types};
    RpcObject<RpcCommands> object;
    NetRpcRawTarget target;
    NetRpcRawStream stream;
};

TEST(NetRpcRawStream_CallsRunOnTheServer) {
    RawBed raw;
    const uint32 step = raw.Number("RpcCommands::Step");
    const uint32 wave = raw.Number("RpcCommands::Wave");
    RpcPacket packet;
    CHECK(!raw.Write(packet) && !packet.more);
    for (int32 round = 0; round < 3; ++round) {
        CHECK((raw.Call(wave, 3 + round) && raw.Call(step, round)));
    }

    CHECK(raw.stream.PendingCalls() == 6);
    REQUIRE(raw.Write(packet));
    // 신뢰가 앞에 실린다. 비신뢰는 실으면 끝이고, 신뢰는 결말을 기다리며 다시 싣지 않는다.
    CHECK(raw.stream.PendingCalls() == 3 && packet.itemCount == 3 && !packet.more);
    RpcPacket again;
    CHECK(!raw.Write(again));
    raw.Deliver(packet);
    CHECK(raw.stream.PendingCalls() == 0);
    CHECK(raw.Ran(6));
}

TEST(NetRpcRawStream_LostCallsGoAgainInOrder) {
    RawBed raw;
    const uint32 step = raw.Number("RpcCommands::Step");
    CHECK(raw.Call(step, 0));
    RpcPacket first;
    REQUIRE(raw.Write(first));
    CHECK(raw.Call(step, 1));
    RpcPacket second;
    REQUIRE(raw.Write(second));
    CHECK(second.itemCount == 1);
    // 뒤의 것이 먼저 닿으면 서버가 앞의 것을 기다린다.
    raw.Deliver(second);
    CHECK(raw.Ran(0));
    raw.Resolve(first, false);
    CHECK(raw.stream.PendingCalls() == 1);
    RpcPacket third;
    REQUIRE(raw.Write(third));
    raw.Deliver(third);
    CHECK(raw.Ran(2));

    // 늦게 온 옛 결말은 아무것도 바꾸지 않는다.
    CHECK(raw.Call(step, 2));
    raw.Resolve(first, true);
    CHECK(raw.stream.PendingCalls() == 1);
}

// 장부가 차면 신뢰는 기다리지만 비신뢰는 실린다.
TEST(NetRpcRawStream_UnreliableCallsDoNotWaitForTheLedger) {
    RawBed raw;
    const uint32 step = raw.Number("RpcCommands::Step");
    const uint32 wave = raw.Number("RpcCommands::Wave");
    for (int32 value = 0; value < 4; ++value) {
        CHECK(raw.Call(step, value));
    }

    CHECK(raw.Call(wave, 2));
    RpcPacket packet;
    REQUIRE(raw.Write(packet, TestPacketBytes, 2));
    CHECK(packet.itemCount == 2 && raw.stream.PendingCalls() == 4);
    raw.Deliver(packet);
    CHECK(raw.Ran(3));

    // 기다리는 비신뢰가 넘치면 오래된 것을 버린다.
    constexpr int32 Extra = 3;
    RawBed full;
    for (int32 value = -Extra; value < static_cast<int32>(NetRpcRawStream::MaxUnreliable);
         ++value) {
        CHECK(full.Call(wave, value));
    }

    CHECK(full.stream.PendingCalls() == NetRpcRawStream::MaxUnreliable);
    REQUIRE(full.Write(packet));
    full.Deliver(packet);
    CHECK(full.Ran(NetRpcRawStream::MaxUnreliable));
}

// 앞의 것이 확정되지 않으면 창만큼만 나간다. 비신뢰는 창에 들지 않는다.
TEST(NetRpcRawStream_SendsNoMoreThanTheWindow) {
    constexpr usize Room = 1'200; // 창이 한 패킷에 들어간다
    RawBed raw;
    const uint32 step = raw.Number("RpcCommands::Step");
    const uint32 wave = raw.Number("RpcCommands::Wave");
    for (usize value = 0; value < NetRpcRawStream::MaxReliable; ++value) {
        CHECK(raw.Call(step, static_cast<int32>(value)));
    }

    const auto refused = raw.Call(step, 0);
    CHECK(!refused && refused.Error() == ErrorCode::CapacityExceeded);
    RpcPacket packet;
    REQUIRE(raw.Write(packet, Room));
    CHECK(packet.itemCount == NetRpcWindow && !packet.more);
    RpcPacket none;
    CHECK(!raw.Write(none, Room));
    raw.Deliver(packet);
    CHECK(raw.stream.PendingCalls() == NetRpcRawStream::MaxReliable - NetRpcWindow);
    CHECK(raw.Call(wave, -1));
    REQUIRE(raw.Write(packet, Room));
    CHECK(packet.itemCount == NetRpcWindow);
    raw.Resolve(packet, false);

    // 순번이 한 바퀴 돌아도 차례를 지킨다.
    usize count = NetRpcWindow;
    while (raw.Write(packet, Room)) {
        raw.Deliver(packet);
        count += packet.itemCount;
    }

    CHECK(count == NetRpcRawStream::MaxReliable && raw.stream.PendingCalls() == 0);
    CHECK(raw.Ran(NetRpcRawStream::MaxReliable));
}

// 패킷과 장부에 남은 만큼만 싣고 나머지가 있다고 한다.
TEST(NetRpcRawStream_FillsSmallPackets) {
    RawBed raw;
    const uint32 step = raw.Number("RpcCommands::Step");
    for (int32 value = 0; value < 20; ++value) {
        CHECK(raw.Call(step, value));
    }

    RpcPacket packet;
    // frame의 머리밖에 들어가지 않는다.
    CHECK(!raw.Write(packet, 8) && packet.more);
    CHECK(raw.stream.PendingCalls() == 20 && packet.itemCount == 0);
    usize count = 0;
    for (const usize items : {usize{3}, TestLedgerItems, TestLedgerItems, TestLedgerItems}) {
        REQUIRE(raw.Write(packet, 80, items));
        CHECK(packet.itemCount > 0 && packet.itemCount <= items);
        raw.Deliver(packet);
        count += packet.itemCount;
        CHECK(raw.stream.PendingCalls() == 20 - count);
        if (items == 3) {
            CHECK(count == 3 && !packet.more); // 장부가 찼으면 이어 쓸 패킷에 맡기지 않는다
        }
    }

    while (raw.Write(packet, 80)) {
        raw.Deliver(packet);
    }

    CHECK(raw.Ran(20));
}

TEST(NetRpcRawStream_RefusesWhatItCannotSend) {
    RawBed raw;
    const uint32 step = raw.Number("RpcCommands::Step");
    const auto fails = [](const Result<void>& called, ErrorCode error) noexcept {
        return !called && called.Error() == error;
    };
    NetRpcRawStream closed;
    const int32 value = 0;
    const void* const arguments[] = {&value};
    CHECK((!closed.IsOpen() && fails(closed.TryCall(step, arguments), ErrorCode::NotReady)));
    CHECK(fails(raw.Call(static_cast<uint32>(raw.target.type->Rpcs().Size()), 0),
                ErrorCode::InvalidArgument));

    // 인자가 자리보다 크다.
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryResize(NetRpcRawStream::MaxArgumentBytes + 1));
    const void* const large[] = {&bytes};
    CHECK(fails(raw.stream.TryCall(raw.Number("RpcCommands::Upload"), large),
                ErrorCode::CapacityExceeded));

    // 참조를 번호로 바꿀 표가 없다. 배열 안에 들었어도 같다.
    const Array<WeakObjectRef<Object>> objects(allocator);
    const void* const references[] = {&objects};
    CHECK(fails(raw.stream.TryCall(raw.Number("RpcCommands::Gather"), references),
                ErrorCode::Unsupported));
    CHECK(raw.stream.PendingCalls() == 0);

    // 서버가 부르는 것이다.
    const auto events = raw.bed.Add<RpcEvents>();
    raw.target.object = events.id;
    raw.target.type = raw.bed.server.replication.Table().At(
        raw.bed.server.replication.Parts(events.id)[0].schema);
    CHECK(raw.Call(step, 0));
    raw.stream.Open(raw.target);
    CHECK(raw.stream.PendingCalls() == 0); // 앞 객체의 것을 버린다
    CHECK(fails(raw.Call(raw.Number("RpcEvents::Tell"), 0), ErrorCode::InvalidArgument));
    CHECK(raw.Call(raw.Number("RpcEvents::Ask"), 0));
}

} // namespace net_rpc_raw_stream_tests_file
} // namespace rocks::net::test
