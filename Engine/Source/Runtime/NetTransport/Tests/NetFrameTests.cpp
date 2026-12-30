#include <TestSupport/Test.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetPacketWriter.h>

namespace rocks::net::test {
namespace net_frame_tests_file {
namespace {

struct Packet {
    uint8 bytes[NetMaxBodyBytes] = {};
    NetPacketWriter writer{Span<uint8>(bytes), NetMaxPacketItems};
};

} // namespace

TEST(NetFrame_WriterAndReaderAgree) {
    Packet packet;
    packet.writer.BeginFrame(NetFrameKind::Ping).WriteBits(0x1122334455667788ULL, 64);
    REQUIRE(packet.writer.EndFrame());
    NetBitWriter& bits = packet.writer.BeginFrame(NetFrameKind::Message);
    bits.WriteBits(5, 3);
    REQUIRE(packet.writer.EndFrame());
    packet.writer.BeginFrame(NetFrameKind::State);
    REQUIRE(packet.writer.EndFrame()); // 빈 내용도 된다
    CHECK(packet.writer.FrameCount() == 3 && packet.writer.HasElicitingFrame());
    CHECK(packet.writer.BytesOf(NetFrameKind::Ping) == 9);
    CHECK(packet.writer.BytesOf(NetFrameKind::Message) == 4);
    CHECK(packet.writer.CountOf(NetFrameKind::State) == 1);

    NetFrameReader reader(packet.writer.Body());
    NetFrameView frame;
    REQUIRE(reader.Next(frame));
    CHECK(frame.kind == NetFrameKind::Ping && frame.nonce == 0x1122334455667788ULL);
    CHECK(frame.byteOffset == 0 && frame.byteCount == 9);
    REQUIRE(reader.Next(frame));
    CHECK(frame.kind == NetFrameKind::Message && frame.content.Size() == 1);
    CHECK(frame.byteOffset == 9 && frame.byteCount == 4 && frame.content[0] == 5);
    REQUIRE(reader.Next(frame));
    CHECK(frame.kind == NetFrameKind::State && frame.content.IsEmpty());
    CHECK(!reader.Next(frame) && !reader.HasFailed());
}

TEST(NetFrame_OverflowingFrameLeavesNothingBehind) {
    Packet packet;
    packet.writer.BeginFrame(NetFrameKind::Ping).WriteBits(1, 64);
    REQUIRE(packet.writer.EndFrame());
    const usize before = packet.writer.Body().Size();
    NetBitWriter& bits = packet.writer.BeginFrame(NetFrameKind::Message);
    packet.writer.Track({.kind = 1, .id = 2});
    for (usize index = 0; index < NetMaxBodyBytes; ++index) {
        bits.WriteBits(0xFF, 8);
    }

    CHECK(!packet.writer.EndFrame());
    CHECK(packet.writer.Body().Size() == before && packet.writer.Items().IsEmpty());
    CHECK(packet.writer.FrameCount() == 1);
    // 되돌린 자리에 다시 쓸 수 있고 앞서 쓴 1이 남지 않는다.
    packet.writer.BeginFrame(NetFrameKind::Message).WriteBits(0, 8);
    REQUIRE(packet.writer.EndFrame());
    CHECK(packet.writer.Body()[before + 3] == 0);
    packet.writer.BeginFrame(NetFrameKind::Datagram).WriteBits(1, 8);
    packet.writer.CancelFrame();
    CHECK(packet.writer.FrameCount() == 2);
}

TEST(NetFrame_LargestContentFillsTheBody) {
    Packet packet;
    const usize room = packet.writer.RemainingContentBytes();
    CHECK(room == NetMaxBodyBytes - 3);
    NetBitWriter& bits = packet.writer.BeginFrame(NetFrameKind::Datagram);
    for (usize index = 0; index < room; ++index) {
        bits.WriteBits(index & 0xFF, 8);
    }

    REQUIRE(packet.writer.EndFrame());
    CHECK(packet.writer.Body().Size() == NetMaxBodyBytes);
    CHECK(packet.writer.RemainingContentBytes() == 0);
}

TEST(NetFrame_ItemLimitFailsTheFrame) {
    uint8 bytes[64] = {};
    NetPacketWriter writer(Span<uint8>(bytes), 2);
    writer.BeginFrame(NetFrameKind::State);
    writer.Track({.kind = 1});
    writer.Track({.kind = 2});
    REQUIRE(writer.EndFrame());
    writer.BeginFrame(NetFrameKind::State);
    writer.Track({.kind = 3});
    CHECK(!writer.EndFrame());
    CHECK(writer.Items().Size() == 2);
}

TEST(NetFrame_AckAndCloseDoNotAskForAnAck) {
    Packet packet;
    packet.writer.BeginFrame(NetFrameKind::Ack);
    NetAckFrame{}.Write(packet.writer.Bits());
    REQUIRE(packet.writer.EndFrame());
    NetBitWriter& bits = packet.writer.BeginFrame(NetFrameKind::Close);
    bits.WriteBits(1, 8);
    bits.WriteBits(0, 8);
    REQUIRE(packet.writer.EndFrame());
    CHECK(!packet.writer.HasElicitingFrame());
}

TEST(NetFrame_ReaderAcceptsZeroPaddingOnly) {
    uint8 bytes[] = {static_cast<uint8>(NetFrameKind::Message), 1, 0, 42, 0, 0, 0};
    NetFrameView frame;
    NetFrameReader good{Span<const uint8>(bytes)};
    CHECK(good.Next(frame) && frame.content[0] == 42);
    CHECK(!good.Next(frame) && !good.HasFailed());
    bytes[6] = 1;
    NetFrameReader bad{Span<const uint8>(bytes)};
    CHECK(bad.Next(frame));
    CHECK(!bad.Next(frame) && bad.HasFailed() && !bad.HasUnknownKind());
}

TEST(NetFrame_ReaderRejectsUnknownKindsAndTruncation) {
    NetFrameView frame;
    const uint8 unknown[] = {NetFrameKindCount};
    NetFrameReader first{Span<const uint8>(unknown)};
    CHECK(!first.Next(frame) && first.HasFailed() && first.HasUnknownKind());
    const uint8 close[] = {static_cast<uint8>(NetFrameKind::Close), 1, 3, 'a', 'b', 'c'};
    for (usize size = 1; size < sizeof(close); ++size) {
        NetFrameReader cut(Span<const uint8>(close, size));
        CHECK(!cut.Next(frame) && cut.HasFailed());
    }

    NetFrameReader whole{Span<const uint8>(close)};
    CHECK(whole.Next(frame) && frame.closeReason == 1 && frame.closeText.Size() == 3);
}

TEST(NetFrame_ReaderSurvivesRandomBytes) {
    uint64 state = 99;
    for (uint32 round = 0; round < 20'000; ++round) {
        uint8 bytes[48];
        for (uint8& value : bytes) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            value = static_cast<uint8>(state >> 56);
        }

        bytes[0] = static_cast<uint8>(bytes[0] % NetFrameKindCount);
        NetFrameReader reader(Span<const uint8>(bytes, 1 + round % sizeof(bytes)));
        NetFrameView frame;
        uint32 total = 0;
        while (reader.Next(frame)) {
            CHECK(frame.byteCount != 0);
            total += frame.byteCount;
        }

        CHECK(total <= sizeof(bytes));
    }
}

TEST(NetFrame_NamesAreKnown) {
    for (uint8 kind = 0; kind < NetFrameKindCount; ++kind) {
        CHECK(!(StringView(NetFrameKindName(static_cast<NetFrameKind>(kind))) ==
                StringView("unknown")));
    }

    for (uint8 reason = 0; reason < NetCloseReasonCount; ++reason) {
        CHECK(!(StringView(NetCloseReasonName(static_cast<NetCloseReason>(reason))) ==
                StringView("unknown")));
    }

    CHECK(StringView(NetCloseReasonName(static_cast<NetCloseReason>(200))) ==
          StringView("unknown"));
}

} // namespace net_frame_tests_file
} // namespace rocks::net::test
