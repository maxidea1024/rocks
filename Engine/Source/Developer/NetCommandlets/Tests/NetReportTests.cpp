#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetCommandlets/NetReportCommandlet.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetMessageHead.h>
#include <NetTransport/NetPacketWriter.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <stdio.h>
#include <string.h>

namespace rocks::net::test {
namespace net_report_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;

struct Body {
    void Ping(uint64 nonce) noexcept {
        writer.BeginFrame(NetFrameKind::Ping).WriteBits(nonce, 64);
        CHECK(writer.EndFrame());
    }

    void Ack(uint16 largest, uint64 mask, uint8 stallCount) noexcept {
        NetAckFrame ack;
        ack.largest = largest;
        ack.mask[0] = mask;
        ack.delayUs = 2000;
        ack.stallCount = stallCount;
        ack.Write(writer.BeginFrame(NetFrameKind::Ack));
        CHECK(writer.EndFrame());
    }

    uint8 bytes[256] = {};
    NetPacketWriter writer{Span<uint8>(bytes), NetMaxPacketItems};
};

void Add(NetCaptureWriter& writer, NetCaptureDirection direction, uint64 number, uint64 timeNs,
         Span<const uint8> body) noexcept {
    NetCapturedPacket packet;
    packet.connection = 4;
    packet.direction = direction;
    packet.number = number;
    packet.timeNs = timeNs;
    packet.tick = static_cast<uint32>(number);
    packet.datagramBytes = static_cast<uint16>(body.Size() + 29);
    packet.body = body;
    writer.AddPacket(packet);
}

// 다섯을 보내고 0, 1, 3만 확인받는다. 2는 손실이고 4는 결말을 모른다.
Span<const uint8> WriteSample(NetCaptureWriter& writer, uint8 stallCount = 0) noexcept {
    writer.Begin({.tickRate = 60, .buildId = "b"});
    writer.AddConnection(
        {.id = 4, .startNs = 0, .closeReason = NetCloseReason::Quit, .address = "192.0.2.1:7777"});
    for (uint64 number = 0; number < 5; ++number) {
        Body body;
        body.Ping(number);
        Add(writer, NetCaptureDirection::Sent, number, (100 + number) * Millisecond,
            body.writer.Body());
    }

    // mask의 bit 0은 largest - 1(2번)이다.
    Body ack;
    ack.Ack(3, 0b110, stallCount);
    Add(writer, NetCaptureDirection::Received, 0, 155 * Millisecond, ack.writer.Body());
    const uint8 broken[] = {static_cast<uint8>(NetFrameKind::Ping), 1, 2};
    Add(writer, NetCaptureDirection::Received, 1, 1200 * Millisecond, Span<const uint8>(broken));
    NetConnectionEvent event;
    event.kind = NetConnectionEventKind::RttSpike;
    event.timeNs = 600 * Millisecond;
    writer.AddEvent(4, event);
    auto file = writer.TryFinish();
    return file ? file.Value() : Span<const uint8>();
}

bool Contains(StringView text, StringView needle) noexcept {
    if (text.Find(needle, StringComparison::CaseSensitive) != IndexNone) {
        return true;
    }

    printf("report lacks '%.*s':\n%.*s\n", static_cast<int>(needle.ByteCount()), needle.Data(),
           static_cast<int>(text.ByteCount()), text.Data());
    return false;
}

struct Output {
    Output() noexcept : out(NetAllocator()), error(NetAllocator()) {
        sink.context = this;
        sink.write = [](void* context, CommandletStream stream, StringView text) noexcept {
            Output& self = *static_cast<Output*>(context);
            return (stream == CommandletStream::Output ? self.out : self.error).TryAppend(text);
        };
    }

    int32 Run(Span<const StringView> args) noexcept {
        auto code = RunNetReportCommand(nullptr, args, sink);
        return code ? code.Value() : -1;
    }

    String out;
    String error;
    CommandletOutput sink;
};

// 작업 디렉터리 아래의 폴더다. 소멸할 때 지운다.
class ScratchFolder {
public:
    ScratchFolder() noexcept {
        const int count =
            snprintf(path_, sizeof(path_), "rocks-net-report-%llu",
                     static_cast<unsigned long long>(platform::MonotonicNanoseconds()));
        REQUIRE(platform::PhysicalFileSystem().MakeDirectory(path_, static_cast<usize>(count)));
    }

    ~ScratchFolder() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), path_, strlen(path_));
    }

    ScratchFolder(const ScratchFolder&) = delete;
    ScratchFolder& operator=(const ScratchFolder&) = delete;

    StringView Path() const noexcept {
        return StringView(path_);
    }

private:
    char path_[64] = {};
};

} // namespace

TEST(NetReport_SummaryCountsLossAndRtt) {
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer);
    REQUIRE(!file.IsEmpty());
    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetReport(file, {}, text));
    CHECK(Contains(text.View(), "7 packets, 1 malformed"));
    CHECK(Contains(text.View(), "delivered 3 lost 1 (25.00%)"));
    CHECK(Contains(text.View(), "192.0.2.1:7777"));
    // 103 ms에 보내고 155 ms에 확인됐다. 상대가 2 ms 들고 있었다.
    CHECK(Contains(text.View(), "  0 5 190 1 "));
    CHECK(Contains(text.View(), " 25.00 50.00\n"));

    text.Clear();
    REQUIRE(WriteNetReport(file, {.format = NetReportFormat::Csv}, text));
    CHECK(Contains(text.View(), "second,sent_packets,"));
    CHECK(Contains(text.View(), ",3,1,50.000\n"));

    text.Clear();
    REQUIRE(WriteNetReport(file, {.format = NetReportFormat::Json}, text));
    CHECK(Contains(text.View(), "\"lost\""));
    CHECK(Contains(text.View(), "\"timeline\""));
}

// 상대가 멈췄다 풀렸다고 알린 ACK는 확인일 뿐 왕복 시간이 아니다.
TEST(NetReport_StalledPeersGiveNoRtt) {
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer, 1);
    REQUIRE(!file.IsEmpty());
    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetReport(file, {.format = NetReportFormat::Csv}, text));
    CHECK(Contains(text.View(), ",3,1,"));
    CHECK(text.View().Find("50.000", StringComparison::CaseSensitive) == IndexNone);
}

// 멈춘 동안 온 것을 여러 번에 나눠 읽은 상대는 같은 횟수의 ACK를 이어 보낸다. 그것도 멈추기 앞에
// 보낸 것이면 왕복 시간이 아니다.
TEST(NetReport_WhatWaitedForAStalledPeerGivesNoRtt) {
    NetCaptureWriter writer;
    writer.Begin({.tickRate = 60, .buildId = "b"});
    writer.AddConnection(
        {.id = 4, .startNs = 0, .closeReason = NetCloseReason::Quit, .address = "192.0.2.1:7777"});
    Body ping;
    ping.Ping(1);
    const auto send = [&](uint64 number, uint64 timeMs) noexcept {
        Add(writer, NetCaptureDirection::Sent, number, timeMs * Millisecond, ping.writer.Body());
    };
    const auto hear = [&](uint64 number, uint64 timeMs, uint16 largest, uint8 stallCount) noexcept {
        Body ack;
        ack.Ack(largest, 0, stallCount);
        Add(writer, NetCaptureDirection::Received, number, timeMs * Millisecond, ack.writer.Body());
    };
    send(0, 100);
    send(1, 110);
    hear(0, 500, 0, 1);
    hear(1, 520, 1, 1);
    send(2, 530);
    hear(2, 562, 2, 1); // 이것만 왕복 시간이다: 32 ms에서 상대가 들고 있던 2 ms를 뺀다
    // 거듭 멈춰도 그 사이에 표본을 얻으면 같다. 초마다 기다린 것 하나와 재는 것 하나다.
    for (uint32 round = 0; round < 10; ++round) {
        const uint64 number = 3 + uint64{round} * 2;
        const uint64 beginMs = 1'100 + uint64{round} * 1'000;
        const uint8 stallCount = static_cast<uint8>((round + 2) % NetAckStallCounts);
        send(number, beginMs);
        hear(number, beginMs + 400, static_cast<uint16>(number), stallCount);
        send(number + 1, beginMs + 401);
        hear(number + 1, beginMs + 433, static_cast<uint16>(number + 1), stallCount);
    }

    const auto file = writer.TryFinish();
    REQUIRE(file);
    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetReport(file.Value(), {.format = NetReportFormat::Csv}, text));
    CHECK(Contains(text.View(), ",30.000\n"));
    // 둘을 다 쟀으면 (398 + 30) / 2다.
    CHECK(text.View().Find("214.000", StringComparison::CaseSensitive) == IndexNone);
}

TEST(NetReport_TellsWhatTheCaptureHid) {
    for (const bool isGuarded : {false, true}) {
        uint8 bytes[64] = {};
        NetPacketWriter packet{Span<uint8>(bytes), NetMaxPacketItems};
        for (const bool isSecret : {false, true}) {
            NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Message);
            NetMessageHead{.sequence = isSecret ? 8U : 7U, .isSecret = isSecret}.Write(bits);
            bits.WriteBits(0, 24);
            CHECK(packet.EndFrame());
        }

        NetCaptureWriter writer;
        writer.Begin({.tickRate = 60, .buildId = "b"});
        writer.AddConnection({.id = 4, .address = "a"});
        NetCapturedPacket captured;
        captured.connection = 4;
        captured.number = 1;
        captured.direction = NetCaptureDirection::Received;
        captured.isGuarded = isGuarded;
        captured.body = packet.Body();
        writer.AddPacket(captured);
        auto file = writer.TryFinish();
        REQUIRE(file);
        StringBuilder<> text(NetAllocator());
        REQUIRE(WriteNetReport(file.Value(), {.showPacket = true, .packetNumber = 1}, text));
        CHECK(Contains(text.View(), "guarded") == isGuarded);
        CHECK(Contains(text.View(), "sequence 8 part 1/1, 3 content bytes, hidden"));
        CHECK(Contains(text.View(), "sequence 7 part 1/1, 3 content bytes, hidden") == isGuarded);
        CHECK(Contains(text.View(), "sequence 7 part 1/1, 3 content bytes"));
    }
}

TEST(NetReport_ShowsOnePacketAndEvents) {
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer);
    REQUIRE(!file.IsEmpty());
    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetReport(file, {.showPacket = true, .packetNumber = 1}, text));
    CHECK(Contains(text.View(), "sent packet 1"));
    CHECK(Contains(text.View(), "nonce 0000000000000001"));
    CHECK(Contains(text.View(), "received packet 1"));
    CHECK(Contains(text.View(), "malformed"));
    CHECK(WriteNetReport(file, {.showPacket = true, .packetNumber = 99}, text).Error() ==
          ErrorCode::NotFound);
    CHECK(WriteNetReport(file, {.connection = 5, .showPacket = true, .packetNumber = 1}, text)
              .Error() == ErrorCode::NotFound);

    text.Clear();
    REQUIRE(WriteNetReport(file, {.showEvents = true}, text));
    CHECK(Contains(text.View(), "#4 0.500 s"));
    CHECK(Contains(text.View(), NetConnectionEventName(NetConnectionEventKind::RttSpike)));
}

TEST(NetReport_DamagedFilesAreErrors) {
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer);
    REQUIRE(!file.IsEmpty());
    for (usize size = 0; size < file.Size(); ++size) {
        StringBuilder<> text(NetAllocator());
        CHECK(WriteNetReport(Span<const uint8>(file.Data(), size), {}, text).Error() ==
              ErrorCode::CorruptData);
    }

    // 어느 byte가 바뀌어도 끝나고, 읽을 수 있거나 오류다.
    Array<uint8> damaged(NetAllocator());
    REQUIRE(damaged.TryResize(file.Size()));
    for (usize at = 0; at < file.Size(); ++at) {
        for (usize index = 0; index < file.Size(); ++index) {
            damaged[index] = file[index];
        }

        damaged[at] = static_cast<uint8>(damaged[at] ^ 0xFF);
        StringBuilder<> text(NetAllocator());
        auto reported = WriteNetReport(damaged.View(), {}, text);
        CHECK(reported || reported.Error() == ErrorCode::CorruptData ||
              reported.Error() == ErrorCode::Unsupported);
    }
}

TEST(NetReport_CommandChecksItsArguments) {
    const StringView usages[][4] = {
        {"", "", "", ""},
        {"a.rnetcap", "b.rnetcap", "", ""},
        {"a.rnetcap", "--format", "", ""},
        {"a.rnetcap", "--format", "xml", ""},
        {"a.rnetcap", "--conn", "0", ""},
        {"a.rnetcap", "--conn", "4294967296", ""},
        {"a.rnetcap", "--packet", "1x", ""},
        {"a.rnetcap", "--packet", "18446744073709551616", ""},
        {"a.rnetcap", "--unknown", "1", ""},
        {"a.rnetcap", "--conn-events", "--packet", "1"},
        {"a.rnetcap", "--notes", "--conn-events", ""},
        {"a.rnetcap", "--notes", "--object", "1"},
        {"a.rnetcap", "--notes", "--diff", "b"},
        {"a.rnetcap", "--top", "0", ""},
        {"a.rnetcap", "--object", "0", ""},
        {"a.rnetcap", "--object", "3.", ""},
        {"a.rnetcap", "--object", ".3", ""},
        {"a.rnetcap", "--object", "3.256", ""},
        {"a.rnetcap", "--object", "16777216", ""},
        {"a.rnetcap", "--object", "3.1.2", ""},
    };
    for (const auto& usage : usages) {
        usize count = 0;
        while (count < 4 && !usage[count].IsEmpty()) {
            ++count;
        }

        Output output;
        CHECK(output.Run(Span<const StringView>(usage, count)) == 2);
        CHECK(output.out.IsEmpty() && Contains(output.error.View(), "usage: net-report"));
    }

    const StringView missing[] = {"no-such-capture.rnetcap"};
    Output output;
    CHECK(output.Run(Span<const StringView>(missing)) == 1);
    CHECK(Contains(output.error.View(), "cannot read 'no-such-capture.rnetcap'"));
}

// 파일 둘을 읽는 길과, 무엇이 잘못됐는지 알리는 글이다.
TEST(NetReport_CommandReadsFiles) {
    const ScratchFolder scratch;
    NetCaptureWriter writer;
    const Span<const uint8> file = WriteSample(writer);
    String paths[3] = {String(NetAllocator()), String(NetAllocator()), String(NetAllocator())};
    const StringView names[] = {"now.rnetcap", "before.json", "broken.rnetcap"};
    StringBuilder<> json(NetAllocator());
    REQUIRE(WriteNetReport(file, {.format = NetReportFormat::Json}, json));
    const Span<const uint8> contents[] = {
        file,
        Span<const uint8>(reinterpret_cast<const uint8*>(json.View().Data()),
                          json.View().ByteCount()),
        file.Slice(0, file.Size() / 2)};
    for (usize index = 0; index < 3; ++index) {
        StringBuilder<> path(NetAllocator());
        REQUIRE(path.TryAppendFormat("{}/{}", scratch.Path(), names[index]));
        REQUIRE(paths[index].TryAssign(path.View()));
        REQUIRE(WriteFileAtomically(platform::PhysicalFileSystem(), NetAllocator(), path.View(),
                                    contents[index]));
    }

    const struct {
        StringView args[5];
        usize count;
        int32 code;
        StringView text;
    } runs[] = {
        {{paths[0].View()}, 1, 0, "datagram sizes"},
        {{paths[0].View(), "--notes", "--top", "3"}, 4, 0, "notes: 0 of 5 sent packets"},
        {{paths[0].View(), "--diff", paths[1].View()}, 3, 0, "earlier: 0 connections"},
        {{paths[1].View(), "--diff", paths[0].View()}, 3, 0, "later: 0 connections"},
        {{paths[0].View(), "--object", "3.1"}, 3, 1, "no notes about that object"},
        {{paths[0].View(), "--packet", "77"}, 3, 1, "no such packet"},
        {{paths[2].View()}, 1, 1, "not a readable capture file (CorruptData)"},
        {{paths[0].View(), "--diff", paths[2].View()}, 3, 1, "one of them is not a readable"},
        {{paths[0].View(), "--diff", "no-such"}, 3, 1, "cannot read 'no-such'"},
        {{paths[1].View(), "--diff", paths[0].View(), "--conn", "4"}, 5, 1, "--conn needs"},
    };
    for (const auto& run : runs) {
        Output output;
        CHECK(output.Run(Span<const StringView>(run.args, run.count)) == run.code);
        CHECK(Contains(run.code == 0 ? output.out.View() : output.error.View(), run.text));
        CHECK((run.code == 0 ? output.error.IsEmpty() : output.out.IsEmpty()));
    }
}

} // namespace net_report_tests_file
} // namespace rocks::net::test
