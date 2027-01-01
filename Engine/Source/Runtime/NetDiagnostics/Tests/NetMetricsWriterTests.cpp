#include "../Private/NetMetricsBatch.h"
#include "../Private/NetMetricsLog.h"
#include "../Private/NetMetricsText.h"
#include "NetMetricsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetStatPublisher.h>
#include <NetBase/NetTime.h>
#include <NetDiagnostics/NetDiagnostics.h>
#include <NetDiagnostics/NetMetrics.h>
#include <NetSocket/NetMachineName.h>
#include <NetSocket/NetSocket.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 운영 지표의 글과 쓰는 스레드다(Docs/Design/GameNetworking 7.56·7.57절).
namespace rocks::net::test {
namespace net_metrics_writer_tests_file {
namespace {

using metrics::GateFiles;
using metrics::Lines;
using metrics::PatientMs;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;
using rocks::test::config::ScratchTree;

// 지표의 줄과 경고를 센다.
class MetricsLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == LogNetMetrics.Name()) {
            ++lines;
            CHECK(event.level == LogLevel::Info);
            CHECK(lastLine.TryAssign(event.message));
        } else if (event.message.StartsWith("Server metrics")) {
            warnings += event.level == LogLevel::Warning ? 1 : 0;
            summaries += event.level == LogLevel::Info ? 1 : 0;
        } else if (event.message.StartsWith("The list of levels could not be written")) {
            ++levelWarnings;
            CHECK(event.level == LogLevel::Warning);
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    String lastLine{NetAllocator()};
    uint32 lines = 0;
    uint32 warnings = 0;
    uint32 summaries = 0;
    uint32 levelWarnings = 0;
};

// 이 시험의 로그를 counter로 받는다.
struct LogBed {
    LogBed() noexcept : logs(allocator, LogSystemConfig::ForTool()) {
        REQUIRE(logs.AddSink(counter));
        REQUIRE(logs.Start());
    }

    ~LogBed() {
        logs.Stop();
        CHECK(logs.RemoveSink(counter));
    }

    SystemAllocator allocator;
    MetricsLogCounter counter;
    LogSystem logs;
};

struct Target {
    Target() noexcept {
        REQUIRE(scratch.Make());
        (void)path.TryAppendFormat("{}/deep/er/metrics.jsonl",
                                   StringView(scratch.root, scratch.length));
    }

    ScratchTree scratch;
    StringBuilder<> path{NetAllocator()};
};

NetMetricsIdentity SmallIdentity() noexcept {
    NetMetricsIdentity identity;
    CHECK(identity.serverName.TryAssign("eu-1"));
    identity.port = 7777;
    identity.tickRate = 60;
    return identity;
}

void FillSmall(NetMetricsBatch& batch, uint64 sequence, double seconds = 1.0) noexcept {
    batch.time = DateTime::UtcNow();
    batch.sequence = sequence;
    batch.seconds = seconds;
    batch.tickCount = 60;
    REQUIRE(batch.networkMs.TryPushBack(2.5F));
}

void PostSmall(NetMetricsWriter& writer, uint64 sequence, double seconds = 1.0) noexcept {
    NetMetricsBatch* const batch = writer.TryBorrow();
    REQUIRE(batch != nullptr);
    FillSmall(*batch, sequence, seconds);
    writer.Post(*batch);
}

constexpr platform::MemoryOrder Order = platform::MemoryOrder::SequentiallyConsistent;

// 글이 정해진 명단이다. 살아 있는 수와 글을 만든 수를 센다.
class TextDocument final : public NetMetricsDocument {
public:
    TextDocument(StringView words, ErrorCode failure, uint32 failures) noexcept
        : error_(failure), failures_(failures) {
        CHECK(text_.TryAssign(words));
        (void)alive.FetchAdd<Order>(1);
    }

    ~TextDocument() noexcept override {
        (void)alive.FetchSub<Order>(1);
    }

    Result<void> Write(StringBuilderBase& out) const noexcept override {
        (void)writes.FetchAdd<Order>(1);
        // 쓰다 만 글은 다음 것에 섞이지 않아야 한다.
        if (auto written = out.TryAppend(text_.View()); !written || failures_ == 0) {
            return written;
        }

        --failures_;
        return Result<void>::Failure(error_);
    }

    static inline platform::Atomic<uint32> alive{0};
    static inline platform::Atomic<uint32> writes{0};

private:
    String text_{NetAllocator()};
    ErrorCode error_;
    mutable uint32 failures_;
};

void PostText(NetMetricsWriter& writer, StringView text, ErrorCode error = ErrorCode::None,
              uint32 failures = 0) noexcept {
    auto made = UniquePtr<TextDocument>::TryMake(NetAllocator(), text, error, failures);
    REQUIRE(made);
    writer.PostLevels(Move(made.Value()));
}

// 명단 파일의 지금 내용과, 그 폴더에 있는 것의 수다.
struct LevelsTarget {
    LevelsTarget() noexcept {
        REQUIRE(scratch.Make());
        (void)folder.TryAppendFormat("{}/deep/er", StringView(scratch.root, scratch.length));
        (void)path.TryAppendFormat("{}/levels.json", folder.View());
    }

    bool Holds(StringView text) noexcept {
        Array<uint8> bytes(NetAllocator());
        bool existed = false;
        return ReadWholeFile(platform::PhysicalFileSystem(), path.View(), 1'024, bytes, existed) &&
               existed &&
               StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()) == text;
    }

    uint32 FileCount() noexcept {
        uint32 count = 0;
        (void)platform::PhysicalFileSystem().EnumerateDirectory(
            folder.View().Data(), folder.ByteCount(),
            [](const platform::DirectoryEntry&, void* context) noexcept {
                ++*static_cast<uint32*>(context);
                return true;
            },
            &count);
        return count;
    }

    ScratchTree scratch;
    StringBuilder<> folder{NetAllocator()};
    StringBuilder<> path{NetAllocator()};
};

void FillLongest(NetMetricsValues& values) noexcept {
    REQUIRE(values.values.TryPushBack(123'456.789F));
    REQUIRE(values.values.TryPushBack(3e38F));
    values.maximum = 3e38F;
}

// 모든 칸이 있고 저마다 가장 길다.
void FillLongest(NetMetricsIdentity& identity, NetMetricsBatch& batch) noexcept {
    constexpr uint64 Most = NumericLimits<uint64>::Max();
    // 가장 길게 적히는 실수다. 줄에는 1e12에서 잘리고 소수 넷째 자리까지다.
    constexpr double Longest = 987'654'321'098.7654;
    StringBuilder<> name(NetAllocator());
    for (uint32 index = 0; index < 100; ++index) {
        REQUIRE(name.TryAppend("\"\\"));
    }

    const StringView cut = CutMetricsName(name.View());
    REQUIRE(cut.ByteCount() == NetMetricsNameBytes / 2);
    REQUIRE(identity.serverName.TryAssign(cut));
    REQUIRE(identity.build.TryAssign(cut));
    REQUIRE(identity.configuration.TryAssign(cut));
    identity.run = Most;
    identity.maxPlayers = identity.tickRate = NumericLimits<uint32>::Max();
    identity.port = 65'535;
    batch.time = DateTime::UtcNow();
    batch.sequence = Most;
    batch.seconds = Longest;
    batch.isFinal = true;
    platform::MemoryCopy(batch.world, cut.Data(), cut.ByteCount());
    batch.worldBytes = cut.ByteCount();
    batch.workers = batch.bots = batch.players = batch.connections = NumericLimits<uint32>::Max();
    batch.objects = Most;
    REQUIRE(batch.tickMs.TryPushBack(123'456.789F));
    REQUIRE(batch.networkMs.TryPushBack(123'456.789F));
    batch.maxTickMs = batch.maxNetworkMs = Longest;
    batch.tickCount = batch.unsampledTicks = batch.overrunTicks = batch.droppedTicks = Most;
    for (uint64& stage : batch.stageNs) {
        stage = Most;
    }

    batch.laneNs = batch.processCpuNs = batch.processBytes = batch.netBytes = Most;
    batch.hasProcessCpu = batch.hasProcessBytes = true;
    batch.sentDatagrams = batch.recvDatagrams = batch.sentBytes = batch.recvBytes = Most;
    batch.sentWireBytes = batch.recvWireBytes = batch.rpcsReceived = batch.joins = Most;
    for (NetMetricsValues* values :
         {&batch.sentBps, &batch.recvBps, &batch.sentPps, &batch.recvPps, &batch.rttMs,
          &batch.lossPct, &batch.rateBps, &batch.starved}) {
        FillLongest(*values);
    }

    for (NetMetricsSpread& spread : batch.joined) {
        spread = {.count = Most, .p50 = Longest, .p95 = Longest, .maximum = Longest};
    }
}

struct Datagrams final : public NetMetricsStatsdSink {
    void OnDatagram(StringView value) noexcept override {
        ++count;
        longest = value.ByteCount() > longest ? value.ByteCount() : longest;
        CHECK(value.EndsWith("\n"));
        CHECK(text.TryAppend(value));
    }

    StringBuilder<> text{NetAllocator()};
    usize longest = 0;
    uint32 count = 0;
};

// 줄마다 이름:값|종류이고 이름에 못 쓰는 글자가 없다.
uint32 CountStatsdLines(StringView text) noexcept {
    uint32 count = 0;
    usize begin = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (text.Data()[index] != '\n') {
            continue;
        }

        const StringView line(text.Data() + begin, index - begin);
        begin = index + 1;
        ++count;
        StringView name;
        StringView rest;
        StringView value;
        StringView kind;
        CHECK(line.Split(":", name, rest) && rest.Split("|", value, kind));
        CHECK(!name.IsEmpty() && !value.IsEmpty());
        CHECK(kind == StringView("c") || kind == StringView("g"));
        for (usize letter = 0; letter < name.ByteCount(); ++letter) {
            const char c = name.Data()[letter];
            CHECK((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-');
        }
    }

    return count;
}

bool Contains(StringView text, StringView needle) noexcept {
    const bool found = text.Find(needle, StringComparison::CaseSensitive) != IndexNone;
    if (!found) {
        printf("missing '%.*s' in:\n%.*s\n", static_cast<int>(needle.ByteCount()), needle.Data(),
               static_cast<int>(text.ByteCount()), text.Data());
    }

    return found;
}

} // namespace

TEST(NetMetricsText_CutsNamesBetweenLetters) {
    CHECK(CutMetricsName("Arena") == StringView("Arena"));
    CHECK(CutMetricsName("").IsEmpty());
    StringBuilder<> name(NetAllocator());
    for (uint32 index = 0; index < 50; ++index) {
        REQUIRE(name.TryAppend("가"));
    }

    const StringView cut = CutMetricsName(name.View());
    CHECK(cut.ByteCount() == 126 && cut.IsValidUtf8());
    name.Clear();
    for (uint32 index = 0; index < 30; ++index) {
        REQUIRE(name.TryAppend("\x01"));
    }

    CHECK(CutMetricsName(name.View()).ByteCount() == NetMetricsNameBytes / 6);
}

// 모든 칸이 가장 길어도 줄이 상한 안이고, faults만 뒤에서부터 빠진다.
TEST(NetMetricsText_LongestLineFits) {
    REQUIRE(TryRegisterNetTransportStats());
    NetMetricsIdentity identity;
    NetMetricsBatch batch;
    FillLongest(identity, batch);
    char storage[NetMetricsMaxLineBytes];
    const auto write = [&](JsonDocument& document) noexcept {
        FixedStringBuilder line{Span<char>(storage)};
        auto written = WriteNetMetricsLine(identity, batch, line);
        CHECK(written && !line.Truncated());
        CHECK(line.View().EndsWith("\n"));
        CHECK(document.Parse(line.View()).Succeeded());
        return line.ByteCount();
    };
    JsonDocument plain(NetAllocator());
    const usize plainBytes = write(plain);
    printf("longest line without faults %u bytes\n", static_cast<unsigned>(plainBytes));
    CHECK(plain.Root().Find("join").Find("sync_objects").Find("max").IsValid());
    CHECK(plain.Root().Find("tick").Find("unsampled").IsValid());
    CHECK(plain.Root().Find("conn").Find("starved").Find("max").IsValid());
    CHECK(!plain.Root().Find("faults").IsValid() && !plain.Root().Find("cut").IsValid());

    for (uint32 index = 0; index < NetStatRegistry::Count(); ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        if (stat.Kind() == NetStatKind::Counter) {
            REQUIRE(identity.faults.TryPushBack(&stat));
            REQUIRE(batch.faults.TryPushBack(NumericLimits<uint64>::Max()));
        }
    }

    JsonDocument full(NetAllocator());
    (void)write(full);
    auto cut = full.Root().Find("cut").TryGetUInt64();
    REQUIRE(cut && cut.Value() != 0);
    const JsonValue faults = full.Root().Find("faults");
    CHECK(faults.IsObject() ? faults.Size() + cut.Value() == identity.faults.Size()
                            : cut.Value() == identity.faults.Size());

    // 작은 묶음에는 0이 아닌 것만, 앞의 것부터 든다.
    NetMetricsBatch small;
    FillSmall(small, 3);
    REQUIRE(small.faults.TryResize(identity.faults.Size()));
    small.faults[1] = 5;
    char smallStorage[NetMetricsMaxLineBytes];
    FixedStringBuilder line{Span<char>(smallStorage)};
    REQUIRE(WriteNetMetricsLine(identity, small, line));
    JsonDocument parsed(NetAllocator());
    REQUIRE(parsed.Parse(line.View()).Succeeded());
    REQUIRE(parsed.Root().Find("faults").Size() == 1);
    CHECK(parsed.Root().Find("faults").ValueAt(0).TryGetUInt64().Value() == 5);
    const StringView first = identity.faults[1]->Name();
    CHECK(first.EndsWith(parsed.Root().Find("faults").KeyAt(0)));
    CHECK(!parsed.Root().Find("cut").IsValid());
}

TEST(NetMetricsText_StatsdSplitsBetweenLines) {
    REQUIRE(TryRegisterNetTransportStats());
    NetMetricsIdentity identity;
    NetMetricsBatch batch;
    FillLongest(identity, batch);
    StringBuilder<> prefix(NetAllocator());
    REQUIRE(AppendStatsdName(prefix, "my host.가:1|c\n", true));
    CHECK(prefix.View() == StringView("my_host_____1_c_"));
    prefix.Clear();
    REQUIRE(AppendStatsdName(prefix, "eu.1 a", false));
    CHECK(prefix.View() == StringView("eu.1_a"));

    Datagrams datagrams;
    WriteNetMetricsStatsd(identity, batch, prefix.View(), datagrams);
    CHECK(datagrams.count > 1 && datagrams.longest <= NetMetricsMaxStatsdBytes);
    CHECK(CountStatsdLines(datagrams.text.View()) > 60);
    CHECK(Contains(datagrams.text.View(), "eu.1_a.tick.network_ms.p99:"));
    CHECK(Contains(datagrams.text.View(), "eu.1_a.cpu.stage.send.flush:"));
    CHECK(Contains(datagrams.text.View(), "eu.1_a.traffic.sent_bytes:18446744073709551615|c"));
    CHECK(Contains(datagrams.text.View(), "eu.1_a.players:4294967295|g"));
    CHECK(!datagrams.text.View().Contains("eu.1_a.server.name"));
    CHECK(!datagrams.text.View().Contains(".faults."));

    REQUIRE(identity.faults.TryPushBack(&StatConnOpenFailed));
    REQUIRE(batch.faults.TryPushBack(uint64{4}));
    Datagrams faulty;
    WriteNetMetricsStatsd(identity, batch, prefix.View(), faulty);
    CHECK(Contains(faulty.text.View(), "eu.1_a.faults.conn.open_failed:4|c"));
}

// 로그의 한 줄과 파일의 한 줄이 같고, 가장 긴 줄도 로그에 온전히 남는다. 없던 폴더는 만든다.
TEST(NetMetricsWriter_WritesTheSameLineToLogAndFile) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    Target target;
    NetMetricsIdentity identity;
    NetMetricsBatch longest;
    FillLongest(identity, longest);
    identity.tickRate = 240; // 이만큼의 tick이 들 자리를 켤 때 잡는다
    NetMetricsWriter writer;
    CHECK(!writer.IsRunning() && writer.TryBorrow() == nullptr && writer.Stop(PatientMs));
    REQUIRE(writer.TryStart({.filePath = target.path.View()}, Move(identity)));
    CHECK(writer.TryStart({}, SmallIdentity()).Error() == ErrorCode::Busy);
    NetMetricsBatch* const batch = writer.TryBorrow();
    REQUIRE(batch != nullptr);
    *batch = Move(longest);
    writer.Post(*batch);
    CHECK(writer.Stop(PatientMs));
    CHECK(!writer.IsRunning() && !NetMetricsWriter::HasAbandoned());
    CHECK(bed.counter.lines == 1 && bed.counter.warnings == 0 && bed.counter.summaries == 1);
    const Lines lines(target.path.View());
    REQUIRE(lines.Count() == 1 && lines.broken == 0);
    CHECK(lines.longest == bed.counter.lastLine.ByteCount() + 1);
    JsonDocument logged(NetAllocator());
    REQUIRE(logged.Parse(bed.counter.lastLine.View()).Succeeded());
    CHECK(JsonEquals(logged.Root(), lines.At(0)));
}

// 60초마다 사람이 읽는 한 줄이 나온다.
TEST(NetMetricsWriter_SummarizesEveryMinute) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({}, SmallIdentity()));
    for (uint64 index = 0; index < 13; ++index) {
        PostSmall(writer, index, 10.0);
    }

    CHECK(writer.Stop(PatientMs));
    CHECK(bed.counter.lines == 13 && bed.counter.summaries == 2);

    // 끝낼 때는 60초가 안 됐어도 남은 것을 적는다.
    REQUIRE(writer.TryStart({}, SmallIdentity()));
    PostSmall(writer, 0, 10.0);
    NetMetricsBatch* const last = writer.TryBorrow();
    REQUIRE(last != nullptr);
    FillSmall(*last, 1, 10.0);
    last->isFinal = true;
    writer.Post(*last);
    CHECK(writer.Stop(PatientMs));
    CHECK(bed.counter.lines == 15 && bed.counter.summaries == 3);
}

// 실패는 한 번만 알리고, 다시 되면 반쯤 쓴 줄을 끝낸 뒤 쓴다.
TEST(NetMetricsWriter_RecoversFromFailedWrites) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    Target target;
    GateFiles files;
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.filePath = target.path.View(), .files = &files}, SmallIdentity()));
    // 폴더가 없어 두 번 연다.
    PostSmall(writer, 0);
    files.WaitForClosed(1);
    files.BreakWrite();
    PostSmall(writer, 1);
    files.WaitForClosed(2);
    files.FailOpens(2);
    PostSmall(writer, 2);
    PostSmall(writer, 3);
    PostSmall(writer, 4);
    files.WaitForClosed(3);
    files.FailOpens(1);
    PostSmall(writer, 5);
    CHECK(writer.Stop(PatientMs));
    CHECK(bed.counter.lines == 6 && bed.counter.warnings == 2);
    const Lines lines(target.path.View());
    CHECK(lines.broken == 1);
    REQUIRE(lines.Count() == 2);
    CHECK(lines.Number(0, "seq") == 0.0 && lines.Number(1, "seq") == 4.0);
}

// 앞의 서버가 쓰다가 죽어 줄이 끝나지 않은 파일에 이어 써도 새 줄은 온전하다.
TEST(NetMetricsWriter_StartsANewLineAfterACrash) {
    Target target;
    for (const bool isCut : {false, true}) {
        NetMetricsWriter writer;
        REQUIRE(writer.TryStart({.filePath = target.path.View()}, SmallIdentity()));
        PostSmall(writer, isCut ? 1 : 0);
        PostSmall(writer, isCut ? 2 : 0);
        CHECK(writer.Stop(PatientMs));
        if (!isCut) {
            platform::File file;
            REQUIRE(file.Open(platform::PhysicalFileSystem(), target.path.View().Data(),
                              platform::FileOpenMode::Append));
            REQUIRE(file.WriteAll("{\"v\":1,", 7).status);
            REQUIRE(file.Close());
        }
    }

    const Lines lines(target.path.View());
    CHECK(lines.broken == 1);
    REQUIRE(lines.Count() == 4);
    CHECK(lines.Number(2, "seq") == 1.0 && lines.Number(3, "seq") == 2.0);

    // 온전히 끝난 파일에는 빈 줄이 들지 않는다.
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.filePath = target.path.View()}, SmallIdentity()));
    PostSmall(writer, 3);
    CHECK(writer.Stop(PatientMs));
    const Lines more(target.path.View());
    CHECK(more.broken == 1 && more.Count() == 5);
}

// 쓰기에 걸린 스레드는 놓아두고, 풀리면 하던 것만 마치고 조용히 끝난다.
TEST(NetMetricsWriter_LeavesAStuckThread) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    Target target;
    GateFiles files;
    files.Shut();
    CHECK(!NetMetricsWriter::HasAbandoned());
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.filePath = target.path.View(), .files = &files}, SmallIdentity()));
    uint64 posted = 0;
    while (NetMetricsBatch* const batch = writer.TryBorrow()) {
        FillSmall(*batch, posted++);
        writer.Post(*batch);
    }

    CHECK(posted == NetMetricsWriter::MaxBatches);
    files.WaitForOpens(1);
    CHECK(!writer.Stop(20));
    CHECK(!writer.IsRunning());
    CHECK(NetMetricsWriter::HasAbandoned() && NetMetricsWriter::HasAbandoned());
    const uint32 warnings = bed.counter.warnings;
    // 놓아둔 채로 새로 시작할 수 있다.
    REQUIRE(writer.TryStart({}, SmallIdentity()));
    CHECK(writer.Stop(PatientMs));

    files.FailOpens(1); // 실패해도 알리지 않는다
    files.Release();
    while (NetMetricsWriter::HasAbandoned()) {
        platform::SleepFor(1);
    }

    CHECK(bed.counter.warnings == warnings);
    CHECK(bed.counter.lines == 1);
    // 하던 것은 여는 데 실패했고, 기다리던 것들은 쓰지 않았다.
    bool exists = true;
    CHECK(platform::PhysicalFileSystem().FileExists(target.path.View().Data(),
                                                    target.path.ByteCount(), exists));
    CHECK(!exists);
}

// 명단은 통째로 바뀐다. 쓰는 쪽이 밀리면 가운데 것은 쓰지 않는다.
TEST(NetMetricsWriter_KeepsOnlyTheNewestLevels) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    LevelsTarget target;
    GateFiles files;
    NetMetricsWriter writer;
    CHECK(!writer.WritesLevels());
    REQUIRE(writer.TryStart({}, SmallIdentity()));
    CHECK(!writer.WritesLevels() && writer.Stop(PatientMs));
    REQUIRE(writer.TryStart({.levelsPath = target.path.View(), .files = &files}, SmallIdentity()));
    CHECK(writer.WritesLevels());
    TextDocument::writes.Store<Order>(0);
    PostText(writer, "a long first list");
    files.WaitForReplaces(1);
    CHECK(target.Holds("a long first list"));
    files.Shut();
    const uint32 opened = files.Opens();
    PostText(writer, "two");
    files.WaitForOpens(opened + 1);
    PostText(writer, "three");
    PostText(writer, "four");
    PostText(writer, "five");
    // 도는 쪽이 쥔 것과 가장 새 것만 남는다.
    CHECK(TextDocument::alive.Load<Order>() == 2);
    CHECK(target.Holds("a long first list"));
    files.Release();
    CHECK(writer.Stop(PatientMs));
    CHECK(target.Holds("five") && target.FileCount() == 1);
    CHECK(TextDocument::writes.Load<Order>() == 3 && TextDocument::alive.Load<Order>() == 0);
    CHECK(bed.counter.levelWarnings == 0 && bed.counter.lines == 0);
}

// 명단은 다시 바뀌지 않을 수도 있다. 못 쓴 것은 될 때까지 다시 쓰고, 한 번만 알린다.
TEST(NetMetricsWriter_RetriesUnwrittenLevels) {
    enum class Fails : uint8 {
        Opening,
        Replacing,
        Memory,
    };
    for (const Fails fails : {Fails::Opening, Fails::Replacing, Fails::Memory}) {
        LogBed bed;
        const LogInstallScope installed(bed.logs);
        LevelsTarget target;
        GateFiles files;
        NetMetricsWriter writer;
        REQUIRE(
            writer.TryStart({.levelsPath = target.path.View(), .files = &files, .levelsRetryMs = 1},
                            SmallIdentity()));
        PostText(writer, "old");
        files.WaitForReplaces(1);
        files.FailOpens(fails == Fails::Opening ? 3 : 0);
        files.FailReplaces(fails == Fails::Replacing ? 3 : 0);
        PostText(writer, "new", ErrorCode::OutOfMemory, fails == Fails::Memory ? 3 : 0);
        files.WaitForReplaces(2);
        CHECK(target.Holds("new") && target.FileCount() == 1);
        // 되고 나면 다음 실패는 다시 알린다.
        files.FailReplaces(1);
        PostText(writer, "newer");
        files.WaitForReplaces(3);
        CHECK(writer.Stop(PatientMs));
        CHECK(target.Holds("newer") && TextDocument::alive.Load<Order>() == 0);
        CHECK(bed.counter.levelWarnings == 2);
    }
}

// 못 쓴 것을 쥐고 있어도 새 것이 오면 그것만 쓴다. 옛 것은 이미 틀린 명단이다.
TEST(NetMetricsWriter_NewLevelsReplaceUnwrittenOnes) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    LevelsTarget target;
    GateFiles files;
    NetMetricsWriter writer;
    // 새 것이 깨울 때까지 옛 것을 다시 쓰지 않는다.
    REQUIRE(writer.TryStart(
        {.levelsPath = target.path.View(), .files = &files, .levelsRetryMs = 10 * PatientMs},
        SmallIdentity()));
    TextDocument::writes.Store<Order>(0);
    files.FailReplaces(1);
    PostText(writer, "old");
    files.WaitForOpens(1);
    PostText(writer, "new");
    files.WaitForReplaces(1);
    CHECK(writer.Stop(PatientMs));
    CHECK(target.Holds("new") && target.FileCount() == 1);
    CHECK(TextDocument::writes.Load<Order>() == 2 && TextDocument::alive.Load<Order>() == 0);
}

// 다시 쓸 때를 기다리는 동안에도 지표는 나간다. 끝낼 때는 한 번만 더 해 보고 기다리지 않는다.
TEST(NetMetricsWriter_UnwritableLevelsHoldNothing) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    LevelsTarget target;
    GateFiles files;
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.levelsPath = target.path.View(),
                             .files = &files,
                             .levelsRetryMs = platform::InfiniteTimeout},
                            SmallIdentity()));
    files.FailReplaces(1'000);
    PostText(writer, "never");
    files.WaitForClosed(1);
    TextDocument::writes.Store<Order>(0);
    for (uint64 sequence = 0; sequence < 3; ++sequence) {
        PostSmall(writer, sequence);
    }

    CHECK(writer.Stop(PatientMs));
    CHECK(bed.counter.lines == 3 && bed.counter.levelWarnings == 1);
    CHECK(TextDocument::writes.Load<Order>() == 1);
    CHECK(TextDocument::alive.Load<Order>() == 0 && target.FileCount() == 0);
}

// 묶음이 다시 쓸 간격보다 자주 와도 다시 쓰는 때가 미뤄지지 않는다.
TEST(NetMetricsWriter_BatchesDoNotDelayTheRetry) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    LevelsTarget target;
    GateFiles files;
    NetMetricsWriter writer;
    REQUIRE(
        writer.TryStart({.levelsPath = target.path.View(), .files = &files, .levelsRetryMs = 500},
                        SmallIdentity()));
    files.FailReplaces(1);
    PostText(writer, "late");
    const uint64 begin = platform::MonotonicNanoseconds();
    for (uint64 sequence = 0; !target.Holds("late"); ++sequence) {
        REQUIRE(platform::MonotonicNanoseconds() - begin < NetMsToNs(PatientMs));
        if (NetMetricsBatch* const batch = writer.TryBorrow()) {
            FillSmall(*batch, sequence);
            writer.Post(*batch);
        }

        platform::SleepFor(10);
    }

    CHECK(writer.Stop(PatientMs) && bed.counter.levelWarnings == 1);
}

// 글을 만들 수 없는 명단은 버린다. 다음 것은 쓴다.
TEST(NetMetricsWriter_DropsLevelsWithoutText) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    LevelsTarget target;
    GateFiles files;
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.levelsPath = target.path.View(), .files = &files, .levelsRetryMs = 1},
                            SmallIdentity()));
    PostText(writer, "broken", ErrorCode::InvalidArgument, 1);
    while (TextDocument::alive.Load<Order>() != 0) {
        platform::SleepFor(1);
    }

    CHECK(target.FileCount() == 0);
    PostText(writer, "whole");
    CHECK(writer.Stop(PatientMs));
    CHECK(target.Holds("whole") && bed.counter.levelWarnings == 1);
}

// 명단을 쓰다 걸린 스레드도 놓아둔다. 풀리면 기다리던 것은 쓰지 않고 끝난다.
TEST(NetMetricsWriter_LeavesAThreadStuckInLevels) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    LevelsTarget target;
    GateFiles files;
    files.Shut();
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.levelsPath = target.path.View(), .files = &files, .levelsRetryMs = 1},
                            SmallIdentity()));
    PostText(writer, "first");
    files.WaitForOpens(1);
    PostText(writer, "second");
    CHECK(!writer.Stop(20) && NetMetricsWriter::HasAbandoned());
    files.FailOpens(1);
    files.Release();
    while (NetMetricsWriter::HasAbandoned()) {
        platform::SleepFor(1);
    }

    CHECK(bed.counter.levelWarnings == 0 && target.FileCount() == 0);
    CHECK(TextDocument::alive.Load<Order>() == 0);
}

// 묶음을 쓰다 걸려 놓아둔 스레드는 함께 쥔 명단도 쓰지 않는다. 그사이 새 서버가 그 파일을 쓸 수
// 있다.
TEST(NetMetricsWriter_AbandonedThreadsKeepOldLevels) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    LevelsTarget target;
    StringBuilder<> lines(NetAllocator());
    REQUIRE(lines.TryAppendFormat("{}/metrics.jsonl", target.folder.View()));
    GateFiles files;
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart(
        {.filePath = lines.View(), .levelsPath = target.path.View(), .files = &files},
        SmallIdentity()));
    PostText(writer, "new server");
    files.WaitForReplaces(1);
    files.Shut();
    const uint32 opened = files.Opens();
    PostSmall(writer, 0);
    files.WaitForOpens(opened + 1);
    // 다음에 묶음과 명단을 함께 꺼낸다.
    PostSmall(writer, 1);
    PostText(writer, "old server");
    files.PassOne();
    files.WaitForOpens(opened + 2);
    CHECK(!writer.Stop(20) && NetMetricsWriter::HasAbandoned());
    files.Release();
    while (NetMetricsWriter::HasAbandoned()) {
        platform::SleepFor(1);
    }

    CHECK(target.Holds("new server") && TextDocument::alive.Load<Order>() == 0);
}

// 준 경로를 그대로 연다. 루트 바로 아래의 것을 작업 폴더에 쓰지 않는다.
TEST(NetMetricsWriter_LevelsPathIsKeptWhole) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    for (const StringView path : {"/rocks-levels.json", "./rocks-levels.json"}) {
        GateFiles files;
        files.FailOpens(1'000);
        NetMetricsWriter writer;
        REQUIRE(writer.TryStart({.levelsPath = path, .files = &files}, SmallIdentity()));
        PostText(writer, "whole");
        CHECK(writer.Stop(PatientMs));
        CHECK(files.HasOpened(path));
    }
}

// 폴더가 없는 이름은 작업 폴더에 쓴다. 파일이 될 수 없는 경로는 알리고 버린다.
TEST(NetMetricsWriter_LevelsNeedAFileName) {
    LogBed bed;
    const LogInstallScope installed(bed.logs);
    StringBuilder<> name(NetAllocator());
    REQUIRE(name.TryAppendFormat("rocks-levels-{}.json", platform::MonotonicNanoseconds()));
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.levelsPath = name.View()}, SmallIdentity()));
    PostText(writer, "here");
    CHECK(writer.Stop(PatientMs) && bed.counter.levelWarnings == 0);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    bool exists = false;
    CHECK(files.FileExists(name.View().Data(), name.ByteCount(), exists) && exists);
    CHECK(files.Delete(name.View().Data(), name.ByteCount()));

    LevelsTarget target;
    StringBuilder<> folder(NetAllocator());
    REQUIRE(folder.TryAppendFormat("{}/", target.folder.View()));
    // 끝이 구분자인 것과, 이미 폴더가 있는 것이다.
    REQUIRE(
        platform::MakeDirectoryTree(files, target.folder.View().Data(), target.folder.ByteCount()));
    uint32 warnings = 0;
    for (const StringView path : {folder.View(), target.folder.View()}) {
        REQUIRE(writer.TryStart({.levelsPath = path, .levelsRetryMs = 1}, SmallIdentity()));
        PostText(writer, "nowhere");
        // 다시 하지 않으므로 끝내지 않아도 없어진다.
        while (TextDocument::alive.Load<Order>() != 0) {
            platform::SleepFor(1);
        }

        CHECK(writer.Stop(PatientMs) && bed.counter.levelWarnings == ++warnings);
    }
}

TEST(NetMetricsWriter_SurvivesAllocationFailure) {
    rocks::test::NFailAllocator allocator(NetAllocator());
    const ScopedNetAllocatorOverride scope(allocator);
    Target target;
    bool isStarted = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 100 && !isStarted; ++attempt) {
        NetMetricsIdentity identity = SmallIdentity();
        NetMetricsWriter writer;
        allocator.FailOnAttempt(attempt);
        auto started =
            writer.TryStart({.filePath = target.path.View(),
                             .levelsPath = "a/path/that/needs/memory/for/its/letters.json"},
                            Move(identity));
        isStarted = static_cast<bool>(started);
        failures += isStarted ? 0 : 1;
        CHECK(isStarted || (started.Error() == ErrorCode::OutOfMemory && !writer.IsRunning()));
        if (!isStarted) {
            allocator.DisableFailure();
            continue;
        }

        allocator.FailFromAttempt(1);
        CHECK(writer.TryBorrow() == nullptr);
        allocator.DisableFailure();
        PostSmall(writer, 0);
        CHECK(writer.Stop(PatientMs));
    }

    CHECK(isStarted && failures >= 3);
}

// 실제 소켓으로 보낸다. 받는 쪽이 없어도 서버는 돈다.
TEST(NetMetricsWriter_SendsStatsd) {
    NetSocketDesc desc;
    desc.bindAddress = NetAddress::Ipv4Loopback(0);
    auto receiver = NetSocket::TryOpen(desc);
    REQUIRE(receiver);
    NetMetricsWriter writer;
    REQUIRE(writer.TryStart({.statsd = receiver.Value().LocalAddress(), .statsdPrefix = "eu 1.a"},
                            SmallIdentity()));
    PostSmall(writer, 0);
    CHECK(writer.Stop(PatientMs));

    uint8 bytes[2'048];
    NetReceiveSlot slot;
    slot.buffer = Span<uint8>(bytes);
    NetStatBlock stats;
    for (uint32 attempt = 0; attempt < 100 && slot.byteCount == 0; ++attempt) {
        REQUIRE(receiver.Value().TryWaitReadable(1'000));
        REQUIRE(receiver.Value().TryReceive(Span<NetReceiveSlot>(&slot, 1), stats));
    }

    const StringView text(reinterpret_cast<const char*>(bytes), slot.byteCount);
    CHECK(slot.byteCount <= NetMetricsMaxStatsdBytes);
    CHECK(Contains(text, "eu_1.a.server.port:7777|g\n"));
    CHECK(Contains(text, "eu_1.a.tick.network_ms.p50:2.5|g\n"));
}

TEST(NetMachineName_HasOnlyPlainLetters) {
    StringBuilder<> name(NetAllocator());
    REQUIRE(AppendNetMachineName(name));
    CHECK(!name.View().IsEmpty());
    for (usize index = 0; index < name.ByteCount(); ++index) {
        CHECK(name.View().Data()[index] > ' ' && name.View().Data()[index] <= '~');
    }
}

// 콘솔은 간격만 바꾼다. 어디에 쓸지는 명령줄과 설정 파일이 정한다.
TEST(NetMetrics_SettingsAreGuarded) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetDiagnosticsSettings(settings));
    CHECK(NetMetricsSetting().intervalMs == NetMetricsDefaultIntervalMs);
    CHECK(NetMetricsSetting().filePath.IsEmpty() && NetMetricsSetting().statsd.IsEmpty());
    CHECK(NetMetricsSetting().stopTimeoutMs == NetMetricsWriter::DefaultStopMs);
    for (const StringView line :
         {"net.metrics.file x", "net.metrics.statsd x", "net.levels.file x", "net.metrics.prefix x",
          "net.metrics.interval_ms 0", "net.metrics.samples true"}) {
        (void)settings.ExecuteConsoleLine(line, {});
    }

    REQUIRE(settings.Sync());
    CHECK(NetMetricsSetting().intervalMs == 0);
    CHECK(NetMetricsSetting().filePath.IsEmpty() && NetMetricsSetting().statsd.IsEmpty());
    CHECK(NetMetricsSetting().prefix.IsEmpty() && NetMetricsSetting().levelsPath.IsEmpty());
    CHECK(!NetMetricsSetting().keepsSamples);
    REQUIRE(settings.AddAssignment(config::ConfigLayer::Session, "--set", "net.metrics.samples",
                                   "true"));
    REQUIRE(settings.Sync());
    CHECK(NetMetricsSetting().keepsSamples);
    // 명령줄이 주는 꼴이다. 경로는 따옴표 없이 온다.
    // 뒤에 넣은 것이 앞의 --set=을 이긴다.
    REQUIRE(settings.AddAssignment(config::ConfigLayer::Session, "--set", "net.metrics.file",
                                   "other.jsonl"));
    for (const StringView path :
         {"C:\\logs\\my server.jsonl", "/var/log/a=b;c \"d\" 'e'.jsonl", "[logs]/{0}.jsonl"}) {
        REQUIRE(settings.AddAssignment(config::ConfigLayer::Session, "--net-metrics-file",
                                       "net.metrics.file", path));
        REQUIRE(settings.Sync());
        CHECK(NetMetricsSetting().filePath == path);
    }

    REQUIRE(settings.AddAssignment(config::ConfigLayer::Session, "--net-levels-file",
                                   "net.levels.file", "C:\\logs\\my levels.json"));
    REQUIRE(settings.Sync());
    CHECK(NetMetricsSetting().levelsPath == StringView("C:\\logs\\my levels.json"));
}

} // namespace net_metrics_writer_tests_file
} // namespace rocks::net::test
