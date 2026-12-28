#include "../Private/NetRpcWire.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetRpcStats.h>
#include <TestSupport/Test.h>

// Rpc frame의 문법과 통계 이름의 시험이다(Docs/Design/GameNetworking 8.16·8.19절).
namespace rocks::net::test {
namespace net_rpc_wire_tests_file {

constexpr uint32 IndexBits = 18;
constexpr uint32 MaxObjects = 200'000;

NetRpcItem LiveItem() noexcept {
    return {.object = NetObjectId(199'999, 250),
            .stream = 255,
            .reliable = true,
            .live = true,
            .sequence = 63,
            .part = 255,
            .number = 255,
            .length = 40};
}

// item과 그 뒤의 length bit를 쓴다.
usize WriteWhole(NetBitWriter& writer, const NetRpcItem& item) noexcept {
    WriteRpcItem(writer, item, IndexBits);
    for (uint32 bit = 0; bit < item.length; ++bit) {
        writer.WriteBool(bit % 3 == 0);
    }

    CHECK(!writer.HasOverflowed());
    return writer.BitPosition();
}

TEST(NetRpcWire_ItemsRoundTrip) {
    NetRpcItem added = LiveItem();
    added.part = NetObjectReference::AddedPart + 65'535;
    NetRpcItem unreliable = LiveItem();
    unreliable.reliable = false;
    unreliable.sequence = 0;
    NetRpcItem empty{.object = NetObjectId(1, 0), .reliable = true, .live = false, .sequence = 7};
    NetRpcItem plain{.object = NetObjectId(1, 0)};
    for (const NetRpcItem& item : {LiveItem(), added, unreliable, empty, plain}) {
        uint8 bytes[64]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        const usize written = WriteWhole(writer, item);
        CHECK(written - item.length <= NetRpcMaxItemBits);
        NetBitReader reader(writer.View());
        CHECK(reader.ReadBool());
        const NetRpcItem read = ReadRpcItem(reader, IndexBits, MaxObjects);
        CHECK((!reader.HasFailed() && reader.BitPosition() == written - item.length));
        CHECK((read.object == item.object && read.stream == item.stream));
        CHECK((read.reliable == item.reliable && read.live == item.live));
        CHECK((read.sequence == item.sequence && read.part == item.part));
        CHECK((read.number == item.number && read.length == item.length));
    }
}

// 순번은 하위 bit만 간다.
TEST(NetRpcWire_SequencesKeepTheLowBits) {
    NetRpcItem item = LiveItem();
    item.sequence = 0x1234;
    uint8 bytes[64]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    WriteWhole(writer, item);
    NetBitReader reader(writer.View());
    (void)reader.ReadBool();
    CHECK(ReadRpcItem(reader, IndexBits, MaxObjects).sequence ==
          (0x1234 & ((1U << NetRpcSequenceBits) - 1)));
    for (const uint16 expected : {uint16{0}, uint16{31}, uint16{0x1234}, uint16{65'535}}) {
        for (int32 offset = -32; offset < 32; ++offset) {
            const auto received =
                static_cast<uint16>((expected + offset) & ((1 << NetRpcSequenceBits) - 1));
            CHECK(NetRpcSequenceOffset(expected, received) == offset);
        }
    }
}

TEST(NetRpcWire_BrokenItemsFail) {
    const auto fails = [](const NetRpcItem& item, usize bytesGiven) noexcept {
        uint8 bytes[64]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        WriteWhole(writer, item);
        NetBitReader reader(Span<const uint8>(bytes, bytesGiven));
        (void)reader.ReadBool();
        (void)ReadRpcItem(reader, IndexBits, MaxObjects);
        return reader.HasFailed();
    };
    CHECK(!fails(LiveItem(), 64));
    NetRpcItem item = LiveItem();
    item.object = NetObjectId(0, 1); // 자리 0은 없다
    CHECK(fails(item, 64));
    item.object = NetObjectId(MaxObjects, 1);
    CHECK(fails(item, 64));
    item = LiveItem();
    item.part = NetObjectReference::AddedPart; // 더한 부분의 순번은 1부터다
    CHECK(fails(item, 64));
    // 어디에서 잘려도 실패한다. 인자가 모자라도 그렇다.
    item = LiveItem();
    uint8 bytes[64]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    const usize whole = (WriteWhole(writer, item) + 7) / 8;
    for (usize given = 0; given + 1 < whole; ++given) {
        CHECK(fails(item, given));
    }

    CHECK(!fails(item, whole));
}

TEST(NetRpcWire_HeadersRoundTrip) {
    uint8 bytes[2]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    WriteRpcHeader(writer, 13, 24);
    CHECK(writer.BitPosition() == NetRpcHeaderBits);
    NetBitReader reader(writer.View());
    const NetRpcHeader header = ReadRpcHeader(reader);
    CHECK((!reader.HasFailed() && header.worldEpoch == 13 && header.indexBits == 24));
    NetBitReader none(Span<const uint8>(bytes, 1));
    (void)ReadRpcHeader(none);
    CHECK(none.HasFailed());
}

// 가장 큰 머리에 가장 큰 인자가 붙어도 한 frame에 들어간다.
TEST(NetRpcWire_TheLargestArgumentAlwaysFits) {
    static uint8 body[1200];
    NetPacketWriter packet(Span<uint8>(body, NetGuaranteedContentBytes + 3), 1);
    REQUIRE(packet.RemainingContentBytes() >= NetGuaranteedContentBytes);
    NetBitWriter& writer = packet.BeginFrame(NetFrameKind::Rpc);
    const usize start = writer.BitPosition();
    WriteRpcHeader(writer, 1, NetObjectId::IndexBits);
    NetRpcItem item{.object = NetObjectId(1, 0), .reliable = true, .sequence = 1};
    item.part = NetObjectReference::AddedPart + 1;
    item.length = NetRpcMaxArgumentBits;
    WriteRpcItem(writer, item, NetObjectId::IndexBits);
    CHECK(writer.BitPosition() - start == NetRpcHeaderBits + NetRpcMaxItemBits);
    for (uint32 bit = 0; bit < item.length; ++bit) {
        writer.WriteBool(true);
    }

    writer.WriteBool(false);
    CHECK((!writer.HasOverflowed() &&
           writer.BitPosition() - start == NetGuaranteedContentBytes * NetBitsPerByte));
    CHECK(packet.EndFrame());
}

// 메시지 하나로 가는 것이다. 순번을 모두 싣고, 서버가 보낸 것에만 틱이 있다.
TEST(NetRpcWire_MessagesRoundTrip) {
    static uint8 bytes[NetRpcMaxLargeBytes + NetRpcMessageOverheadBytes];
    for (const bool byServer : {true, false}) {
        for (const uint32 length : {0U, 1U, 7U, 40U, NetRpcMaxLargeBits}) {
            NetRpcItem item = LiveItem();
            item.large = true;
            item.sequence = 0xFEDC;
            item.part = NetObjectReference::AddedPart + 65'535;
            item.length = length;
            const uint32 tick = 0xFFFF'FFF0;
            NetBitWriter writer{Span<uint8>(bytes)};
            WriteRpcMessage(writer, {.worldEpoch = 13, .indexBits = NetObjectId::IndexBits},
                            byServer ? &tick : nullptr, item);
            const usize head = writer.BitPosition();
            CHECK(head + NetBitsPerByte <= NetRpcMessageOverheadBytes * NetBitsPerByte);
            for (uint32 bit = 0; bit < length; ++bit) {
                writer.WriteBool(true);
            }

            REQUIRE(!writer.HasOverflowed());
            const usize size = (writer.BitPosition() + NetBitsPerByte - 1) / NetBitsPerByte;
            const auto read = [&](usize given, NetRpcItem& out, uint32& outTick) noexcept {
                NetBitReader reader(Span<const uint8>(bytes, given));
                CHECK(reader.ReadBits(NetBitsPerByte) == NetRpcMessageKind);
                const NetRpcHeader header = ReadRpcHeader(reader);
                CHECK((header.worldEpoch == 13 && header.indexBits == NetObjectId::IndexBits));
                out = ReadRpcMessage(reader, header.indexBits, MaxObjects,
                                     byServer ? &outTick : nullptr);
                return !reader.HasFailed() && reader.BitPosition() == head;
            };
            NetRpcItem got;
            uint32 gotTick = 0;
            CHECK(read(size, got, gotTick));
            CHECK((got.object == item.object && got.stream == item.stream));
            CHECK((got.reliable && got.live && got.large && got.sequence == item.sequence));
            CHECK((got.part == item.part && got.number == item.number && got.length == length));
            CHECK(gotTick == (byServer ? tick : 0));
            // 모자라거나 남으면 틀린 것이다.
            CHECK(!read(size - 1, got, gotTick));
            if (size < sizeof(bytes)) {
                CHECK(!read(size + 1, got, gotTick));
            }
        }
    }
}

TEST(NetRpcWire_BrokenMessagesFail) {
    static uint8 bytes[NetRpcMaxLargeBytes + 2 * NetRpcMessageOverheadBytes];
    const auto fails = [](const NetRpcItem& item) noexcept {
        NetBitWriter writer{Span<uint8>(bytes)};
        WriteRpcMessage(writer, {.worldEpoch = 1, .indexBits = IndexBits}, nullptr, item);
        const usize size =
            (writer.BitPosition() + item.length + NetBitsPerByte - 1) / NetBitsPerByte;
        NetBitReader reader(Span<const uint8>(bytes, size));
        (void)reader.ReadBits(NetBitsPerByte);
        (void)ReadRpcHeader(reader);
        (void)ReadRpcMessage(reader, IndexBits, MaxObjects, nullptr);
        return reader.HasFailed();
    };
    CHECK(!fails(LiveItem()));
    NetRpcItem item = LiveItem();
    item.length = NetRpcMaxLargeBits + 1; // 길이의 폭에는 든다
    CHECK(fails(item));
    item = LiveItem();
    item.object = NetObjectId(0, 1);
    CHECK(fails(item));
    item.object = NetObjectId(MaxObjects, 1);
    CHECK(fails(item));
    item = LiveItem();
    item.part = NetObjectReference::AddedPart;
    CHECK(fails(item));
}

TEST(NetRpcStats_EveryReasonHasItsOwnName) {
    REQUIRE(TryRegisterNetReplicationStats());
    constexpr uint32 Count = static_cast<uint32>(NetRpcDrop::WorldEnded) + 1;
    CHECK(NetRpcDropName(NetRpcDrop::None) == StringView("none"));
    for (uint32 one = 1; one < Count; ++one) {
        const StringView name = NetRpcDropName(static_cast<NetRpcDrop>(one));
        for (uint32 other = 0; other < one; ++other) {
            CHECK(!(name == NetRpcDropName(static_cast<NetRpcDrop>(other))));
        }

        // 통계 이름은 이것으로 끝난다.
        bool counted = false;
        for (const NetRpcStage stage :
             {NetRpcStage::Call, NetRpcStage::Send, NetRpcStage::Receive}) {
            const NetStat* stat = FindRpcDropStat(stage, static_cast<NetRpcDrop>(one));
            counted = counted || stat != nullptr;
            CHECK((stat == nullptr || StringView(stat->Name()).EndsWith(name)));
        }

        CHECK(counted);
    }

    for (const NetRpcStage stage : {NetRpcStage::Call, NetRpcStage::Send, NetRpcStage::Receive}) {
        CHECK(FindRpcDropStat(stage, NetRpcDrop::None) == nullptr);
    }

    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    CountRpcDrop(&stats, NetRpcStage::Send, NetRpcDrop::PartGone, 3);
    CountRpcDrop(&stats, NetRpcStage::Send, NetRpcDrop::PartGone, 0);
    CountRpcDrop(nullptr, NetRpcStage::Send, NetRpcDrop::PartGone);
    CHECK(stats.Total(*FindRpcDropStat(NetRpcStage::Send, NetRpcDrop::PartGone)) == 3);
}

} // namespace net_rpc_wire_tests_file
} // namespace rocks::net::test
