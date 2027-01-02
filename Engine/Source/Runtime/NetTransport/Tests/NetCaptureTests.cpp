#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetMessageHead.h>
#include <NetTransport/NetPacketWriter.h>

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

constexpr usize ContentBytes = 6;

// Ping, 나뉜 메시지의 조각, 나뉘지 않은 메시지, 상태 frame이 든 본문이다. 내용은 모두 0xA5다.
struct Mixed {
    explicit Mixed(bool isSecret) noexcept {
        writer.BeginFrame(NetFrameKind::Ping).WriteBits(0xA5A5, 64);
        CHECK(writer.EndFrame());
        AddMessage({.sequence = 700, .fragment = 2, .fragmentCount = 5, .isSecret = isSecret});
        AddMessage({.sequence = 701});
        Fill(writer.BeginFrame(NetFrameKind::State));
        CHECK(writer.EndFrame());
    }

    void AddMessage(const NetMessageHead& head) noexcept {
        NetBitWriter& bits = writer.BeginFrame(NetFrameKind::Message);
        head.Write(bits);
        Fill(bits);
        CHECK(writer.EndFrame());
    }

    static void Fill(NetBitWriter& bits) noexcept {
        for (usize index = 0; index < ContentBytes; ++index) {
            bits.WriteBits(0xA5, 8);
        }
    }

    uint8 bytes[256] = {};
    NetPacketWriter writer{Span<uint8>(bytes), NetMaxPacketItems};
};

// 내용이 모두 이 값인지다.
bool IsFilled(Span<const uint8> content, uint8 value) noexcept {
    for (const uint8 byte : content) {
        if (byte != value) {
            return false;
        }
    }

    return content.Size() == ContentBytes;
}

// ring에 담긴 Mixed가 머리는 그대로이고 내용은 기대대로인지 본다.
void CheckMixed(const NetCapturedPacket& packet, bool firstHidden, bool secondHidden) noexcept {
    NetFrameReader frames(packet.body);
    NetFrameView frame;
    REQUIRE(frames.Next(frame));
    CHECK(frame.kind == NetFrameKind::Ping && frame.nonce == 0xA5A5);
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(frames.Next(frame));
        REQUIRE(frame.kind == NetFrameKind::Message);
        NetBitReader content(frame.content);
        NetMessageHead head;
        REQUIRE(head.Read(content));
        CHECK(head.sequence == 700 + index && head.fragmentCount == (index == 0 ? 5 : 1));
        CHECK(head.fragment == (index == 0 ? 2 : 0));
        const bool isHidden = index == 0 ? firstHidden : secondHidden;
        CHECK(IsFilled(content.TakeBytes(ContentBytes), isHidden ? 0 : 0xA5));
        CHECK(content.RemainingBits() == 0);
    }

    REQUIRE(frames.Next(frame));
    CHECK(frame.kind == NetFrameKind::State && IsFilled(frame.content, 0xA5));
    CHECK(!frames.Next(frame) && !frames.HasFailed());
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
                       value.connection == 3 && value.body.Size() == packets % 5 &&
                       value.isGuarded == (packets % 4 == 1);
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
        NetCapturedPacket packet = PacketOf(number, Span<const uint8>(body, number % 5));
        packet.isGuarded = number % 4 == 1;
        writer.AddPacket(packet);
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
    // 본문이 들어가는 가장 작은 크기를 찾는다. 항목 표도 이 크기에 든다.
    uint8 body[64] = {};
    usize capacity = 1;
    for (; capacity < 1024; ++capacity) {
        ring.SetCapacity(capacity);
        ring.Add(PacketOf(2, Span<const uint8>(body)));
        if (ring.Count() == 1) {
            break;
        }
    }

    CHECK((capacity > sizeof(body) && capacity < 1024));
    ring.SetCapacity(capacity - 1);
    ring.Add(PacketOf(1, Span<const uint8>(body)));
    CHECK(ring.Count() == 0);
    ring.Add(PacketOf(2, Span<const uint8>(body, sizeof(body) - 1)));
    CHECK(ring.Count() == 1);
}

TEST(NetCapture_RingHidesMarkedMessages) {
    for (const bool isSecret : {false, true}) {
        const Mixed mixed(isSecret);
        uint8 before[sizeof(mixed.bytes)];
        for (usize index = 0; index < sizeof(before); ++index) {
            before[index] = mixed.bytes[index];
        }

        NetCaptureRing ring;
        ring.SetCapacity(4096);
        NetCapturedPacket packet;
        packet.body = mixed.writer.Body();
        ring.Add(packet);
        packet.isGuarded = true;
        ring.Add(packet);
        REQUIRE(ring.Count() == 2);
        CheckMixed(ring.At(0), isSecret, false);
        CHECK(!ring.At(0).isGuarded && ring.At(1).isGuarded);
        CheckMixed(ring.At(1), true, true);
        // 보낼 본문은 그대로다.
        for (usize index = 0; index < sizeof(before); ++index) {
            CHECK(mixed.bytes[index] == before[index]);
        }
    }
}

TEST(NetCapture_RingHidesWhatItCannotReadBeforeTheJoin) {
    constexpr uint8 Message = static_cast<uint8>(NetFrameKind::Message);
    struct Case {
        uint8 tail[8];
        usize size;
        usize kept; // 지운 것에서 남는 앞부분
    };
    const Case cases[] = {
        {{Message, 200, 0, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5}, 8, 3},      // 길이가 본문을 넘는다
        {{Message, 200}, 2, 2},                                       // 길이가 잘렸다
        {{99, 0xA5, 0xA5, 0xA5, 0xA5}, 5, 1},                         // 모르는 종류
        {{0, 0xA5, 0xA5, 0xA5}, 4, 1},                                // 0이 아닌 채움
        {{static_cast<uint8>(NetFrameKind::Ping), 0xA5, 0xA5}, 3, 1}, // 잘린 Ping
    };
    for (const Case& item : cases) {
        for (const bool isGuarded : {false, true}) {
            uint8 body[64] = {static_cast<uint8>(NetFrameKind::Ping), 7};
            constexpr usize Whole = 9;
            for (usize index = 0; index < item.size; ++index) {
                body[Whole + index] = item.tail[index];
            }

            NetCaptureRing ring;
            ring.SetCapacity(256);
            NetCapturedPacket packet;
            packet.body = Span<const uint8>(body, Whole + item.size);
            packet.isGuarded = isGuarded;
            ring.Add(packet);
            REQUIRE(ring.Count() == 1);
            const Span<const uint8> held = ring.At(0).body;
            REQUIRE(held.Size() == Whole + item.size);
            for (usize index = 0; index < held.Size(); ++index) {
                const bool isKept = !isGuarded || index < Whole + item.kept;
                CHECK(held[index] == (isKept ? body[index] : 0));
            }
        }
    }

    // 틀린 머리(나눴다면서 조각이 하나)도 읽은 네 byte는 남아 지운 뒤에도 틀린 것으로 읽힌다.
    uint8 body[16] = {};
    NetPacketWriter writer{Span<uint8>(body), NetMaxPacketItems};
    NetBitWriter& bits = writer.BeginFrame(NetFrameKind::Message);
    bits.WriteBits(0x3FF, 10);
    bits.WriteBits(3, 2); // 비밀이고 나뉘었다
    bits.WriteBits(0, 16);
    bits.WriteBits(0xFFFFF, 20);
    REQUIRE(writer.EndFrame());
    NetCaptureRing ring;
    ring.SetCapacity(256);
    NetCapturedPacket packet;
    packet.body = writer.Body();
    for (const bool isGuarded : {false, true}) {
        // 들인 뒤에도 비밀 표시가 선 메시지다.
        packet.isGuarded = isGuarded;
        ring.Add(packet);
        const Span<const uint8> held = ring.At(ring.Count() - 1).body;
        constexpr usize Kept = 3 + 4;
        for (usize index = 0; index < held.Size(); ++index) {
            CHECK(held[index] == (index < Kept ? body[index] : 0));
        }

        NetFrameReader frames(held);
        NetFrameView frame;
        REQUIRE(frames.Next(frame));
        NetBitReader content(frame.content);
        NetMessageHead head;
        CHECK(!head.Read(content) && head.isSecret);
    }
}

TEST(NetCapture_RingKeepsAHeadWithWrongPadding) {
    // 나뉘지 않은 비밀 메시지인데 맞춤 bit가 0이 아니다. 머리 두 byte만 남는다.
    uint8 body[3 + 2 + ContentBytes] = {static_cast<uint8>(NetFrameKind::Message),
                                        2 + ContentBytes};
    body[3] = 7;
    body[4] = 0xF4;
    for (usize index = 5; index < sizeof(body); ++index) {
        body[index] = 0xA5;
    }

    NetCaptureRing ring;
    ring.SetCapacity(256);
    NetCapturedPacket packet;
    packet.body = Span<const uint8>(body);
    ring.Add(packet);
    REQUIRE(ring.Count() == 1);
    const Span<const uint8> held = ring.At(0).body;
    for (usize index = 0; index < held.Size(); ++index) {
        CHECK(held[index] == (index < 5 ? body[index] : 0));
    }
}

TEST(NetCapture_RingHidesAfterItWraps) {
    const Mixed mixed(true);
    NetCaptureRing ring;
    // 본문 셋이 들어가지 않아 자리가 계속 돈다.
    ring.SetCapacity(mixed.writer.Body().Size() * 5 / 2);
    NetCapturedPacket packet;
    packet.body = mixed.writer.Body();
    for (uint32 index = 0; index < 40; ++index) {
        packet.isGuarded = index % 3 == 0;
        ring.Add(packet);
        REQUIRE(ring.Count() != 0 && ring.Count() < 3);
        for (uint32 at = 0; at < ring.Count(); ++at) {
            CheckMixed(ring.At(at), true, ring.At(at).isGuarded);
        }
    }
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

TEST(NetCapture_UnknownPacketFlagsAreCorruptData) {
    const uint8 body[] = {1, 2, 3};
    NetCaptureWriter writers[2];
    Span<const uint8> files[2];
    for (uint32 index = 0; index < 2; ++index) {
        NetCapturedPacket packet = PacketOf(0, Span<const uint8>(body));
        packet.isGuarded = index == 1;
        writers[index].Begin({});
        writers[index].AddConnection({.id = 3, .address = "a"});
        writers[index].AddPacket(packet);
        auto file = writers[index].TryFinish();
        REQUIRE(file);
        files[index] = file.Value();
    }

    // 표시만 다른 두 파일은 표시의 byte 하나가 다르다.
    Array<uint8> changed(NetAllocator());
    REQUIRE(files[0].Size() == files[1].Size() && changed.TryResize(files[0].Size()));
    usize at = files[0].Size();
    for (usize index = 0; index < files[0].Size(); ++index) {
        changed[index] = files[0][index];
        if (files[0][index] != files[1][index]) {
            CHECK(at == files[0].Size());
            at = index;
        }
    }

    REQUIRE(at != files[0].Size());
    Counter counter;
    REQUIRE(TryReadNetCapture(changed.View(), counter));
    for (const uint8 flags : {uint8{4}, uint8{5}, uint8{0x80}}) {
        changed[at] = flags;
        CHECK(TryReadNetCapture(changed.View(), counter).Error() == ErrorCode::CorruptData);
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
