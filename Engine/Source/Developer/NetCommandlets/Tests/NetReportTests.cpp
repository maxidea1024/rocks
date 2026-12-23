#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetCommandlets/NetReportCommandlet.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetPacketWriter.h>
#include <stdio.h>

namespace rocks::net::test {
namespace net_report_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;

struct Body {
    void Ping(uint64 nonce) noexcept {
        writer.BeginFrame(NetFrameKind::Ping).WriteBits(nonce, 64);
        CHECK(writer.EndFrame());
    }

    void Ack(uint16 largest, uint64 mask) noexcept {
        NetAckFrame ack;
        ack.largest = largest;
        ack.mask[0] = mask;
        ack.delayUs = 2000;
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
Span<const uint8> WriteSample(NetCaptureWriter& writer) noexcept {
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
    ack.Ack(3, 0b110);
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

} // namespace net_report_tests_file
} // namespace rocks::net::test
