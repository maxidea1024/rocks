#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <TestSupport/Test.h>
#include <Core/FileRead.h>
#include <NetBase/NetMemory.h>
#include <NetDiagnostics/NetDiagnostics.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetTransportSettings.h>

namespace rocks::net::test {
namespace net_diagnostics_tests_file {
namespace {

using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;
using rocks::test::config::ScratchTree;

constexpr uint32 TicksPerSecond = 60;

struct Quiet final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader&) noexcept override {
        return NetFrameOutcome::Rejected;
    }

    bool WriteFrames(NetConnection&, NetPacketWriter&, uint32) noexcept override {
        return false;
    }
};

struct Counter final : public NetCaptureVisitor {
    void OnConnection(const NetCaptureConnection& value) noexcept override {
        ++connections;
        reason = value.closeReason;
        masked = value.address.Find("*", StringComparison::CaseSensitive) != IndexNone;
    }

    void OnPacket(const NetCapturedPacket& value) noexcept override {
        ++packets;
        ordered = ordered && value.timeNs >= lastNs;
        lastNs = value.timeNs;
    }

    void OnEvent(uint32, const NetConnectionEvent&) noexcept override {
        ++events;
    }

    uint32 connections = 0;
    uint32 packets = 0;
    uint32 events = 0;
    uint64 lastNs = 0;
    NetCloseReason reason = NetCloseReason::None;
    bool masked = false;
    bool ordered = true;
};

bool ReadCapture(StringView path, Counter& counter) noexcept {
    Array<uint8> bytes(NetAllocator());
    bool existed = false;
    return ReadWholeFile(platform::PhysicalFileSystem(), path, 1 << 24, bytes, existed) &&
           existed && TryReadNetCapture(bytes.View(), counter);
}

bool Contains(StringView text, StringView needle) noexcept {
    if (text.Find(needle, StringComparison::CaseSensitive) != IndexNone) {
        return true;
    }

    printf("report lacks '%.*s':\n%.*s\n", static_cast<int>(needle.ByteCount()), needle.Data(),
           static_cast<int>(text.ByteCount()), text.Data());
    return false;
}

// 서버와 클라이언트들, 그리고 둘을 다 보는 진단이다.
struct Scene {
    bool Start(usize captureBytes = 64 << 10, uint32 clients = 1) noexcept {
        NetConnectionBedDesc desc;
        desc.clientCount = clients;
        desc.connection.captureBytes = captureBytes;
        desc.connection.timeoutMs = 3'000;
        if (!scratch.Make() || !bed.TryInitialize(desc, quiet, quiet) || !bed.TryConnectAll()) {
            return false;
        }

        bed.Run(TicksPerSecond);
        NetDiagnosticsDesc diagnosticsDesc;
        diagnosticsDesc.captureDirectory = StringView(scratch.root, scratch.length);
        diagnosticsDesc.maxDumpsPerMinute = 2;
        return bed.Server().ConnectionCount() == clients &&
               diagnostics.TryInitialize(diagnosticsDesc) &&
               diagnostics.TryAdd("server", bed.Server()) &&
               diagnostics.TryAdd("client", bed.Client(0));
    }

    void Run(uint32 ticks) noexcept {
        for (uint32 index = 0; index < ticks; ++index) {
            bed.Step();
            diagnostics.Update();
        }
    }

    ScratchTree scratch;
    Quiet quiet;
    NetConnectionBed bed;
    NetDiagnostics diagnostics; // 끝점보다 먼저 떨어진다
};

struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

} // namespace

TEST(NetDiagnostics_NamesAreUniqueAndPlain) {
    Scene scene;
    REQUIRE(scene.Start());
    NetConnectionBed other;
    Quiet quiet;
    REQUIRE(other.TryInitialize({}, quiet, quiet));
    CHECK(scene.diagnostics.TryAdd("server", other.Server()).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.diagnostics.TryAdd("again", scene.bed.Server()).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.diagnostics.TryAdd("", other.Server()).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.diagnostics.TryAdd("a:b", other.Server()).Error() == ErrorCode::InvalidArgument);
    scene.diagnostics.Remove(scene.bed.Server());
    CHECK(scene.diagnostics.TryAdd("server", other.Server()));
    scene.diagnostics.Remove(other.Server());
}

TEST(NetDiagnostics_DescribesConnections) {
    Scene scene;
    REQUIRE(scene.Start());
    StringBuilder<> text(NetAllocator());
    REQUIRE(scene.diagnostics.DescribeConnections(text));
    CHECK(Contains(text.View(), "server on "));
    CHECK(Contains(text.View(), "1 connections, 0 handshakes pending"));
    CHECK(Contains(text.View(), " open "));
    text.Clear();
    REQUIRE(scene.diagnostics.DescribeConnection(text, "server:1"));
    CHECK(Contains(text.View(), "server:1 "));
    CHECK(Contains(text.View(), "violations 0"));
    text.Clear();
    REQUIRE(scene.diagnostics.DescribeConnection(text, "1"));
    text.Clear();
    CHECK(scene.diagnostics.DescribeConnection(text, "server:2").Error() == ErrorCode::NotFound);
    CHECK(scene.diagnostics.DescribeConnection(text, "server").Error() == ErrorCode::NotFound);
    CHECK(scene.diagnostics.DescribeConnection(text, "").Error() == ErrorCode::NotFound);
    CHECK(scene.diagnostics.DescribeConnection(text, "server:x").Error() == ErrorCode::NotFound);
    CHECK(scene.diagnostics.DescribeConnection(text, "99999999999999999999").Error() ==
          ErrorCode::NotFound);

    // 끝난 연결도 한동안 볼 수 있다.
    scene.bed.ClientConnection(0)->Close(NetCloseReason::Quit);
    scene.Run(5);
    text.Clear();
    REQUIRE(scene.diagnostics.DescribeConnection(text, "server:1"));
    CHECK(Contains(text.View(), "closed after"));
    CHECK(Contains(text.View(), NetCloseReasonName(NetCloseReason::Quit)));
    CHECK(scene.diagnostics.LastCapturePath().IsEmpty());
    CHECK(scene.diagnostics.TryDumpCapture("server:1").Error() == ErrorCode::NotFound);
}

TEST(NetDiagnostics_StatsFilterByArea) {
    Scene scene;
    REQUIRE(scene.Start());
    StringBuilder<> text(NetAllocator());
    REQUIRE(scene.diagnostics.DescribeStats(text, "packet"));
    CHECK(Contains(text.View(), "net.packet.sent "));
    CHECK(text.View().Find("net.socket.", StringComparison::CaseSensitive) == IndexNone);
    text.Clear();
    REQUIRE(scene.diagnostics.DescribeStats(text, ""));
    CHECK(Contains(text.View(), "net.socket."));
    scene.diagnostics.ResetStats();
    text.Clear();
    REQUIRE(scene.diagnostics.DescribeStats(text, "packet"));
    CHECK(text.View().Find("net.packet.sent ", StringComparison::CaseSensitive) == IndexNone);
}

#if ROCKS_WITH_NET_CAPTURE
TEST(NetDiagnostics_DumpWritesTheRing) {
    Scene scene;
    REQUIRE(scene.Start());
    auto path = scene.diagnostics.TryDumpCapture("server:1");
    REQUIRE(path);
    CHECK(path.Value().View() == scene.diagnostics.LastCapturePath());
    Counter counter;
    REQUIRE(ReadCapture(path.Value().View(), counter));
    CHECK(counter.connections == 1 && counter.reason == NetCloseReason::None);
    CHECK(counter.ordered && counter.events != 0);
    NetConnection* connection = scene.bed.Server().FindConnection(1);
    REQUIRE(connection != nullptr);
    CHECK(counter.packets == connection->Capture().Count());
}

TEST(NetDiagnostics_AbnormalClosesAreDumpedUpToTheLimit) {
    Scene scene;
    REQUIRE(scene.Start(64 << 10, 4));
    for (uint32 index = 0; index < 4; ++index) {
        // Timeout으로 닫으면 상대에게 알리지 않는다. 서버 쪽도 timeout으로 끝난다.
        scene.bed.ClientConnection(index)->Close(NetCloseReason::Timeout);
    }

    scene.Run(5 * TicksPerSecond);
    CHECK(scene.bed.Server().ConnectionCount() == 0);
    REQUIRE(!scene.diagnostics.LastCapturePath().IsEmpty());
    // 1분에 둘까지다. 파일 이름의 순번으로 센다.
    CHECK(Contains(scene.diagnostics.LastCapturePath(), "-2-server-"));
    Counter counter;
    REQUIRE(ReadCapture(scene.diagnostics.LastCapturePath(), counter));
    CHECK(counter.connections == 1 && counter.packets != 0);
    CHECK(IsAbnormalClose(counter.reason));
}

TEST(NetDiagnostics_ContinuousCaptureHoldsEverything) {
    Scene scene;
    // ring이 꺼져 있어도 캡처하는 동안 켠다.
    REQUIRE(scene.Start(0));
    CHECK(scene.diagnostics.TryStopCapture().Error() == ErrorCode::NotFound);
    CHECK(scene.diagnostics.TryStartCapture("nobody").Error() == ErrorCode::NotFound);
    REQUIRE(scene.diagnostics.TryStartCapture("server"));
    CHECK(scene.diagnostics.TryStartCapture("client").Error() == ErrorCode::AlreadyExists);
    NetConnection* connection = scene.bed.Server().FindConnection(1);
    REQUIRE(connection != nullptr && connection->Capture().IsEnabled());
    scene.Run(10 * TicksPerSecond);
    const uint64 expected = connection->Capture().TotalCount();
    auto path = scene.diagnostics.TryStopCapture();
    REQUIRE(path);
    CHECK(!connection->Capture().IsEnabled() && !scene.diagnostics.IsCapturing());
    Counter counter;
    REQUIRE(ReadCapture(path.Value().View(), counter));
    CHECK(counter.packets == expected && expected > 40);
    CHECK(counter.connections == 1);
}

TEST(NetDiagnostics_ContinuousCaptureKeepsClosedConnections) {
    Scene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.diagnostics.TryStartCapture("server"));
    scene.Run(10);
    scene.bed.ClientConnection(0)->Close(NetCloseReason::Quit);
    scene.Run(10);
    CHECK(scene.bed.Server().ConnectionCount() == 0);
    // 끝점을 빼면 그 캡처도 끝난다.
    scene.diagnostics.Remove(scene.bed.Server());
    CHECK(!scene.diagnostics.IsCapturing());
    Counter counter;
    REQUIRE(ReadCapture(scene.diagnostics.LastCapturePath(), counter));
    CHECK(counter.connections == 2 && counter.reason == NetCloseReason::Quit);
    CHECK(counter.packets != 0 && counter.events != 0);
}

TEST(NetDiagnostics_LiveConnectionsComeBeforeClosedOnes) {
    Scene scene;
    REQUIRE(scene.Start());
    Quiet quiet;
    NetConnectionBed other;
    REQUIRE(other.TryInitialize({}, quiet, quiet) && other.TryConnectAll());
    other.Run(TicksPerSecond);
    REQUIRE(scene.diagnostics.TryAdd("other", other.Server()));
    scene.bed.ClientConnection(0)->Close(NetCloseReason::Quit);
    scene.Run(5);
    StringBuilder<> text(NetAllocator());
    REQUIRE(scene.diagnostics.DescribeConnection(text, "1"));
    CHECK(Contains(text.View(), "other:1 "));
    scene.diagnostics.Remove(other.Server());
    text.Clear();
    REQUIRE(scene.diagnostics.DescribeConnection(text, "1"));
    CHECK(Contains(text.View(), "closed after"));
}

TEST(NetDiagnostics_CommandsReachTheBoundObject) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(RegisterNetDiagnosticsSettings(settings));
    REQUIRE(RegisterNetDiagnosticsSettings(settings));
    Scene scene;
    REQUIRE(scene.Start());
    REQUIRE(settings.AddAssignment(config::ConfigLayer::Session, "test", "net.capture.directory",
                                   "\"unused\""));
    REQUIRE(settings.Sync());
    auto made = SharedPtr<Transcript>::TryMake(fixture.system, fixture.system);
    REQUIRE(made);
    Transcript& transcript = *made.Value();
    const auto run = [&](StringView line) noexcept {
        transcript.text.Clear();
        const bool accepted =
            static_cast<bool>(settings.ExecuteConsoleLine(line, made.Value())) && settings.Sync();
        CHECK(accepted);
        return transcript.text.View();
    };
    REQUIRE(scene.diagnostics.TryBindCommands(settings));
    CHECK(Contains(run("net.conns"), "server on "));
    CHECK(Contains(run("net.conn server:1"), "server:1 "));
    CHECK(Contains(run("net.conn 77"), "no such connection"));
    CHECK(Contains(run("net.stats packet"), "net.packet.sent "));
    CHECK(Contains(run("net.capture"), "usage:"));
    CHECK(Contains(run("net.capture start server"), "capturing"));
    CHECK(Contains(run("net.capture start"), "already running"));
    CHECK(Contains(run("net.capture dump 77"), "capture failed"));
#if ROCKS_WITH_NET_SIMULATION && !ROCKS_BUILD_RELEASE
    CHECK(Contains(run("net.sim.conn 1 Nope"), "usage:"));
    CHECK(run("net.sim.conn 1 Poor").IsEmpty());
    CHECK(Contains(run("net.sim.rebind nobody"), "no such endpoint"));
    CHECK(Contains(run("net.sim.fail_path 77"), "no such connection"));
    REQUIRE(settings.AddAssignment(config::ConfigLayer::Session, "test", "net.sim.loss", "25"));
    REQUIRE(settings.Sync());
    scene.diagnostics.Update();
    CHECK(scene.bed.Server().Simulator()->Conditions().lossPercent == 25.0F);
    CHECK(Contains(run("net.sim"), "loss 25"));
#endif
    scene.diagnostics.UnbindCommands(settings);
    CHECK(run("net.conns").Find("server on ", StringComparison::CaseSensitive) == IndexNone);
}
#endif

TEST(NetDiagnostics_OverlayShowsTheFirstOpenConnection) {
    Scene scene;
    REQUIRE(scene.Start());
    auto overlay = scene.diagnostics.TryMakeOverlay();
    REQUIRE(overlay);
    CHECK(overlay.Value().rttMs > 0.0 && !overlay.Value().isUnstable);
    CHECK(overlay.Value().sentKilobitsPerSecond > 0.0);
    CHECK(overlay.Value().sendLimitKilobitsPerSecond == 512.0);
    CHECK(scene.diagnostics.TryMakeOverlay("client:1").Value().sendLimitKilobitsPerSecond == 128.0);
    CHECK(scene.diagnostics.TryMakeOverlay("server:9").Error() == ErrorCode::NotFound);
    StringBuilder<> text(NetAllocator());
    NetOverlay value;
    value.rttMs = 45.4;
    value.isSendLimited = true;
    REQUIRE(AppendNetOverlay(text, value));
    CHECK(text.View() == StringView("ping 45 ms loss 0.0% in 0 kbps out 0 kbps SEND LIMITED"));

    scene.bed.ClientConnection(0)->Close(NetCloseReason::Quit);
    scene.Run(5);
    CHECK(scene.diagnostics.TryMakeOverlay().Error() == ErrorCode::NotFound);
}

#if ROCKS_WITH_NET_SIMULATION
TEST(NetDiagnostics_AFailedPathRecoversOnANewAddress) {
    Scene scene;
    REQUIRE(scene.Start());
    NetConnection* connection = scene.bed.Server().FindConnection(1);
    REQUIRE(connection != nullptr);
    CHECK(scene.diagnostics.TryFailPath("server:9").Error() == ErrorCode::NotFound);
    REQUIRE(scene.diagnostics.TryFailPath("server:1"));
    scene.Run(TicksPerSecond + TicksPerSecond / 2);
    CHECK(connection->IsUnstable());
    CHECK(scene.diagnostics.TryRebind("nobody").Error() == ErrorCode::NotFound);
    REQUIRE(scene.diagnostics.TryRebind("client"));
    scene.Run(TicksPerSecond);
    CHECK(!connection->IsUnstable());
    CHECK(connection->RemoteAddress() == scene.bed.Client(0).LocalAddress());
}

TEST(NetDiagnostics_FreezeStopsTraffic) {
    Scene scene;
    REQUIRE(scene.Start());
    NetConnection* connection = scene.bed.Server().FindConnection(1);
    REQUIRE(connection != nullptr);
    scene.diagnostics.FreezeSimulation(1500);
    scene.Run(TicksPerSecond + TicksPerSecond / 4);
    CHECK(connection->IsUnstable());
    StringBuilder<> text(NetAllocator());
    StringBuilder<> silent(NetAllocator());
    REQUIRE(scene.diagnostics.DescribeConnection(text, "server:1"));
    REQUIRE(silent.TryAppendFormat("silent {:.0f} ms",
                                   static_cast<double>(connection->SilenceNs()) / 1'000'000.0));
    CHECK(Contains(text.View(), silent.View()));
    scene.Run(TicksPerSecond);
    CHECK(!connection->IsUnstable() && connection->State() == NetConnectionState::Open);
}
#endif

} // namespace net_diagnostics_tests_file
} // namespace rocks::net::test
