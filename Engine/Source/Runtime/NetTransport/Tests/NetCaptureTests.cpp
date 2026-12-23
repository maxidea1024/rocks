#include <TestSupport/Test.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetCapture.h>

namespace rocks::net::test {
namespace net_capture_tests_file {
namespace {

NetCapturedPacket PacketOf(uint64 number, Span<const uint8> body) noexcept {
    NetCapturedPacket packet;
    packet.number = number;
    packet.timeNs = number * 10;
    packet.tick = static_cast<uint32>(number);
    packet.connection = 3;
    packet.datagramBytes = static_cast<uint16>(body.Size() + 29);
    packet.direction = number % 2 == 0 ? NetCaptureDirection::Sent : NetCaptureDirection::Received;
    packet.body = body;
    return packet;
}

struct Counter final : public NetCaptureVisitor {
    void OnBegin(const NetCaptureInfo& value) noexcept override {
        ++begins;
        tickRate = value.tickRate;
        buildMatches = value.buildId == StringView("build-1");
    }

    void OnConnection(const NetCaptureConnection& value) noexcept override {
        ++connections;
        connectionMatches = value.id == 3 && value.startNs == 55 &&
                            value.closeReason == NetCloseReason::Timeout &&
                            value.address == StringView("203.0.113.7:7777");
    }

    void OnPacket(const NetCapturedPacket& value) noexcept override {
        packetsMatch = packetsMatch && value.number == packets && value.timeNs == packets * 10 &&
                       value.connection == 3 && value.body.Size() == packets % 5;
        ++packets;
    }

    void OnEvent(uint32 connection, const NetConnectionEvent& value) noexcept override {
        ++events;
        eventMatches = connection == 3 && value.kind == NetConnectionEventKind::RttSpike &&
                       value.timeNs == 9 && value.tick == 8 && value.first == 7 &&
                       value.second == 6;
    }

    uint32 begins = 0;
    uint32 connections = 0;
    uint64 packets = 0;
    uint32 events = 0;
    uint32 tickRate = 0;
    bool buildMatches = false;
    bool connectionMatches = false;
    bool packetsMatch = true;
    bool eventMatches = false;
};

// 묶음 종류가 모두 든 파일이다.
Span<const uint8> WriteSample(NetCaptureWriter& writer) noexcept {
    const uint8 body[5] = {1, 2, 3, 4, 5};
    writer.Begin({.tickRate = 60, .buildId = "build-1"});
    writer.AddConnection({.id = 3,
                          .startNs = 55,
                          .closeReason = NetCloseReason::Timeout,
                          .address = "203.0.113.7:7777"});
    for (uint64 number = 0; number < 8; ++number) {
        writer.AddPacket(PacketOf(number, Span<const uint8>(body, number % 5)));
    }

    NetConnectionEvent event;
    event.kind = NetConnectionEventKind::RttSpike;
    event.timeNs = 9;
    event.tick = 8;
    event.first = 7;
    event.second = 6;
    writer.AddEvent(3, event);
    auto file = writer.TryFinish();
    return file ? file.Value() : Span<const uint8>();
}

} // namespace

TEST(NetCapture_RingKeepsTheNewestPackets) {
    NetCaptureRing ring;
    uint8 body[100];
    for (usize index = 0; index < sizeof(body); ++index) {
        body[index] = static_cast<uint8>(index);
    }

    ring.Add(PacketOf(0, Span<const uint8>(body)));
    CHECK(!ring.IsEnabled() && ring.Count() == 0);
    ring.SetCapacity(1000);
    for (uint64 number = 0; number < 500; ++number) {
        const usize size = number * 37 % 101;
        ring.Add(PacketOf(number, Span<const uint8>(body, size)));
        CHECK(ring.TotalCount() == number + 1);
        REQUIRE(ring.Count() != 0);
        // 남은 것은 이어진 번호이고 본문이 온전하다.
        for (uint32 index = 0; index < ring.Count(); ++index) {
            const NetCapturedPacket packet = ring.At(index);
            CHECK(packet.number == number + 1 - ring.Count() + index);
            REQUIRE(packet.body.Size() == packet.number * 37 % 101);
            for (usize at = 0; at < packet.body.Size(); ++at) {
                CHECK(packet.body[at] == at);
            }
        }
    }

    ring.SetCapacity(0);
    CHECK(ring.Count() == 0 && ring.TotalCount() == 0);
}

TEST(NetCapture_RingSkipsBodiesLargerThanItself) {
    NetCaptureRing ring;
    ring.SetCapacity(64);
    uint8 body[65] = {};
    ring.Add(PacketOf(1, Span<const uint8>(body)));
    CHECK(ring.Count() == 0);
    ring.Add(PacketOf(2, Span<const uint8>(body, 64)));
    CHECK(ring.Count() == 1);
}

TEST(NetCapture_FileRoundTrips) {
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer);
    REQUIRE(!file.IsEmpty() && writer.ByteCount() == file.Size());
    Counter counter;
    REQUIRE(TryReadNetCapture(file, counter));
    CHECK(counter.begins == 1 && counter.tickRate == 60 && counter.buildMatches);
    CHECK(counter.connections == 1 && counter.connectionMatches);
    CHECK(counter.packets == 8 && counter.packetsMatch);
    CHECK(counter.events == 1 && counter.eventMatches);
}

TEST(NetCapture_EveryTruncationIsCorruptData) {
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer);
    REQUIRE(!file.IsEmpty());
    for (usize size = 0; size < file.Size(); ++size) {
        Counter counter;
        CHECK(TryReadNetCapture(Span<const uint8>(file.Data(), size), counter).Error() ==
              ErrorCode::CorruptData);
    }
}

TEST(NetCapture_DamagedBytesNeverReadOutside) {
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer);
    REQUIRE(!file.IsEmpty());
    Array<uint8> damaged(NetAllocator());
    REQUIRE(damaged.TryResize(file.Size()));
    constexpr uint8 Changes[] = {0x01, 0x80, 0xFF};
    for (usize at = 0; at < file.Size(); ++at) {
        for (const uint8 change : Changes) {
            for (usize index = 0; index < file.Size(); ++index) {
                damaged[index] = file[index];
            }

            damaged[at] = static_cast<uint8>(damaged[at] ^ change);
            Counter counter;
            auto read = TryReadNetCapture(damaged.View(), counter);
            CHECK(read || read.Error() == ErrorCode::CorruptData ||
                  read.Error() == ErrorCode::Unsupported);
        }
    }
}

TEST(NetCapture_LongTextIsCutAtACharacter) {
    char text[NetCaptureMaxTextBytes + 8];
    for (char& value : text) {
        value = 'a';
    }

    // 상한에 걸친 세 byte 글자("가")다.
    text[NetCaptureMaxTextBytes - 1] = static_cast<char>(0xEA);
    text[NetCaptureMaxTextBytes] = static_cast<char>(0xB0);
    text[NetCaptureMaxTextBytes + 1] = static_cast<char>(0x80);
    struct Reader final : public NetCaptureVisitor {
        void OnBegin(const NetCaptureInfo& value) noexcept override {
            byteCount = value.buildId.ByteCount();
            valid = value.buildId.IsValidUtf8();
        }

        usize byteCount = 0;
        bool valid = false;
    } reader;
    NetCaptureWriter writer;
    writer.Begin({.buildId = StringView(text, sizeof(text))});
    auto file = writer.TryFinish();
    REQUIRE(file);
    REQUIRE(TryReadNetCapture(file.Value(), reader));
    CHECK(reader.byteCount == NetCaptureMaxTextBytes - 1 && reader.valid);
}

} // namespace net_capture_tests_file
} // namespace rocks::net::test
