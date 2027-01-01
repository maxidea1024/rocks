#include <Base/InitializerList.h>
#include <NetBotTool/NetBotArguments.h>
#include <NetBotTool/NetSweepPlan.h>
#include <NetBotTool/NetSweepWindow.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <math.h>

// 측정 파일 읽기, 서버의 명령줄, 지표 묶음과 그 값이다(Docs/Design/GameNetworking 7.59절).
namespace rocks::net::test {
namespace net_sweep_tests_file {
namespace {

constexpr StringView Whole = R"({
  // 사람이 고치는 파일이다
  server: { program: "NetBench", args: ["--serve", "--scene", "steady"], port: 7800, count: 2 },
  base: { connections: 100, actors: 1000, "tick rate": "60 Hz", fast: true, sendRate: 64000 },
  axes: { connections: [1, 50, 200], actors: [5000, 1000, 100], sendRate: [32000] },
  pass: { connections: "--connections {}", actors: "--actors {}", "tick rate": "--rate={} --x {}",
          fast: "--set=a.fast={}", sendRate: "--set net.rate.max={}" },
  levels: "all", joinRate: 20, warmSeconds: 0, measureSeconds: 7, runs: 2,
  affinity: { server: "0-3,8", bots: "4-7" }, otherCpuCores: 0.25, measure: "join",
})";

bool Reads(StringView text, NetSweepPlan& plan, StringView expected = {}) noexcept {
    StringBuilder<> why(NetAllocator());
    const bool isRead = TryReadNetSweepPlan(text, plan, why).IsOk();
    CHECK(isRead == why.IsEmpty());
    CHECK(why.View().Contains(expected));
    return isRead;
}

// 서버와 base와 pass가 있는 파일에 more를 더한다.
bool ReadsWith(StringView more, StringView expected = {}) noexcept {
    StringBuilder<> text(NetAllocator());
    CHECK(text.TryAppendFormat("{{server: {{program: \"S\"}}, base: {{connections: 10, a: 5}}, "
                               "pass: {{a: \"-a {{}}\"}}, {}}}",
                               more));
    NetSweepPlan plan;
    return Reads(text.View(), plan, expected);
}

bool Is(const Array<String>& texts, std::initializer_list<StringView> expected) noexcept {
    bool isSame = texts.Size() == expected.size();
    usize index = 0;
    for (const StringView text : expected) {
        isSame = isSame && texts[index].View() == text;
        ++index;
    }

    return isSame;
}

} // namespace

TEST(NetSweepPlan_ReadsEveryField) {
    NetSweepPlan plan;
    REQUIRE(Reads(Whole, plan));
    CHECK(plan.program.View() == StringView("NetBench") && plan.port == 7800);
    CHECK(Is(plan.arguments, {"--serve", "--scene", "steady"}));
    CHECK(plan.levels == NetBotLevels::All && plan.measuresJoin);
    CHECK(plan.warmSeconds == 0 && plan.measureSeconds == 7 && plan.runs == 2);
    CHECK(plan.serverCores == 0x10F && plan.botCores == 0xF0 && plan.otherCpuCores == 0.25);

    NetSweepValues values(NetAllocator());
    REQUIRE(TryMakeNetSweepValues(plan, nullptr, 0, values));
    CHECK(FindNetSweepValue(plan, values.View(), "tick rate") == StringView("60 Hz"));
    CHECK(FindNetSweepValue(plan, values.View(), "fast") == StringView("true"));
    CHECK(FindNetSweepValue(plan, values.View(), "nothing").IsEmpty());
    CHECK(ReadNetSweepNumber(plan, values.View(), NetSweepServers, 9) == 2);
    CHECK(ReadNetSweepNumber(plan, values.View(), NetSweepJoinRate, 9) == 20);
    CHECK(ReadNetSweepNumber(plan, values.View(), "tick rate", 9) == 9);

    // 적지 않은 것의 값이다.
    REQUIRE(Reads("{server: {program: 'S'}, base: {connections: 3}, pass: {}}", plan));
    CHECK(plan.port == 7777 && plan.axes.IsEmpty() && plan.levels == NetBotLevels::Persistent);
    CHECK(plan.warmSeconds == 30 && plan.measureSeconds == 120 && plan.runs == 3);
    CHECK(plan.serverCores == 0 && plan.otherCpuCores == 0.5 && !plan.measuresJoin);
    REQUIRE(TryMakeNetSweepValues(plan, nullptr, 0, values));
    CHECK(ReadNetSweepNumber(plan, values.View(), NetSweepServers, 9) == 1);
    CHECK(ReadNetSweepNumber(plan, values.View(), NetSweepJoinRate, 9) == 15);
}

TEST(NetSweepPlan_PutsTheBaseInEachAxis) {
    NetSweepPlan plan;
    REQUIRE(Reads(Whole, plan) && plan.axes.Size() == 3);
    // 없으면 제자리에 끼우고, 있으면 한 번만 둔다. 내림이어도 된다.
    CHECK(Is(plan.axes[0].values, {"1", "50", "100", "200"}) && plan.axes[0].baseIndex == 2);
    CHECK(Is(plan.axes[1].values, {"5000", "1000", "100"}) && plan.axes[1].baseIndex == 1);
    // 값이 하나면 기준값에서 그쪽으로 간다.
    CHECK(Is(plan.axes[2].values, {"64000", "32000"}) && plan.axes[2].baseIndex == 0);

    NetSweepValues values(NetAllocator());
    REQUIRE(TryMakeNetSweepValues(plan, &plan.axes[1], 2, values));
    CHECK(FindNetSweepValue(plan, values.View(), "actors") == StringView("100"));
    CHECK(FindNetSweepValue(plan, values.View(), "connections") == StringView("100"));

    REQUIRE(Reads("{server: {program: 'S'}, base: {connections: 9}, axes: {connections: [1, 2]}, "
                  "pass: {}}",
                  plan));
    CHECK(Is(plan.axes[0].values, {"1", "2", "9"}) && plan.axes[0].baseIndex == 2);
}

TEST(NetSweepPlan_RefusesWhatItCannotPass) {
    CHECK(ReadsWith(""));
    CHECK(!ReadsWith("other: 1", "no field \"other\""));
    CHECK(!ReadsWith("axes: {b: [1]}", "\"b\" needs its usual value"));
    CHECK(!ReadsWith("axes: {a: []}", "1 to 64 numbers"));
    CHECK(!ReadsWith("axes: {a: ['7']}", "1 to 64 numbers"));
    CHECK(!ReadsWith("axes: {a: [1, 3, 2]}", "run one way"));
    CHECK(!ReadsWith("axes: {a: [1, 1]}", "run one way"));
    CHECK(!ReadsWith("axes: {connections: [1, 2.5]}", "whole number"));
    CHECK(!ReadsWith("axes: {servers: [17]}", "from 1 to 16"));
    CHECK(!ReadsWith("axes: {joinRate: [0]}", "whole number"));
    CHECK(!ReadsWith("axes: 1", "must be an object"));
    CHECK(!ReadsWith("levels: 'some'", "\"levels\""));
    CHECK(!ReadsWith("joinRate: 0", "\"joinRate\""));
    CHECK(!ReadsWith("measure: 'all'", "\"measure\""));
    CHECK(!ReadsWith("measureSeconds: 0", "\"measureSeconds\""));
    CHECK(!ReadsWith("warmSeconds: -1", "\"warmSeconds\""));
    CHECK(!ReadsWith("runs: 21", "\"runs\""));
    CHECK(!ReadsWith("otherCpuCores: -0.5", "\"otherCpuCores\""));
    CHECK(!ReadsWith("affinity: {server: '0-1'}", "\"affinity\""));
    CHECK(!ReadsWith("affinity: {server: '0-1', bots: '1-2'}", "share cores"));
    for (const StringView cores : {"", "3-1", "64", "1,", "a", "1--2"}) {
        StringBuilder<> text(NetAllocator());
        REQUIRE(text.TryAppendFormat("affinity: {{server: '{}', bots: '60'}}", cores));
        CHECK(!ReadsWith(text.View(), "like \"0-3,8\""));
    }

    NetSweepPlan plan;
    CHECK(!Reads("{base: {}, pass: {}}", plan, "\"server\" is missing"));
    CHECK(!Reads("[]", plan, "must be an object"));
    CHECK(!Reads("{\n\nserver: }", plan, "line 3"));
    CHECK(!Reads("{server: {}, base: {connections: 1}, pass: {}}", plan, "\"program\""));
    CHECK(!Reads("{server: {program: 'S', x: 1}, base: {connections: 1}, pass: {}}", plan,
                 "no field \"x\""));
    CHECK(!Reads("{server: {program: 'S', args: [1]}, base: {connections: 1}, pass: {}}", plan,
                 "\"args\""));
    CHECK(!Reads("{server: {program: 'S'}, base: {}, pass: {}}", plan, "\"connections\""));
    CHECK(!Reads("{server: {program: 'S'}, base: {connections: 0}, pass: {}}", plan, "whole"));
    CHECK(!Reads("{server: {program: 'S'}, base: {connections: 1, x: 2}, pass: {}}", plan,
                 "\"x\" never reaches the server"));
    CHECK(!Reads("{server: {program: 'S'}, base: {connections: 1}, pass: {y: '{}'}}", plan,
                 "no value in \"base\""));
    CHECK(!Reads("{server: {program: 'S'}, base: {connections: 1, x: 2}, pass: {x: '-x'}}", plan,
                 "with {} in it"));
    CHECK(!Reads("{server: {program: 'S'}, base: {connections: 1, joinRate: 2}, joinRate: 3, "
                 "pass: {}}",
                 plan, "given twice"));
    CHECK(!Reads("{server: {program: 'S', port: 65534}, base: {connections: 1}, "
                 "axes: {servers: [2, 3]}, pass: {}}",
                 plan, "no port"));
    CHECK(Reads("{server: {program: 'S', port: 65534}, base: {connections: 1}, "
                "axes: {servers: [2]}, pass: {}}",
                plan));
}

TEST(NetSweepPlan_KeepsItsOwnSettings) {
    NetSweepPlan plan;
    const auto reads = [&](StringView argument, StringView pattern, StringView why) noexcept {
        StringBuilder<> text(NetAllocator());
        CHECK(text.TryAppendFormat("{{server: {{program: 'S', args: ['-q', '{}']}}, "
                                   "base: {{connections: 1, x: 2}}, pass: {{x: '{}'}}}}",
                                   argument, pattern));
        return Reads(text.View(), plan, why);
    };
    CHECK(reads("--set=net.send.rate=1", "--set=net.tick={}", ""));
    CHECK(reads("net.server.port", "-x {} --set net.session.max_players_x={}", ""));
    // 도구가 뒤에 넘기는 것을 모두 안다.
    Array<String> passed(NetAllocator());
    Array<StringView> values(NetAllocator());
    REQUIRE(TryMakeNetSweepValues(plan, nullptr, 0, values));
    REQUIRE(AppendNetSweepServerArguments(plan, values.View(),
                                          {.port = 1, .metrics = "m", .levels = "l"}, passed));
    usize owned = 0;
    for (const String& argument : passed) {
        if (argument.View().StartsWith("--set=net.") &&
            !argument.View().StartsWith("--set=net.send") &&
            !argument.View().StartsWith("--set=net.session.max_players_x")) {
            CHECK(!reads(argument.View(), "{}", "is set by this program"));
            ++owned;
        }
    }

    CHECK(owned == 11);
    CHECK(!reads("net.server.port=9", "{}", "net.server.port is set by this program"));
    CHECK(!reads("-q", "-x --set net.metrics.interval_ms={}", "net.metrics.interval_ms is set"));
    CHECK(!reads("-q", "--set=net.session.max_pending={}", "net.session.max_pending is set"));
    CHECK(!reads("--net-metrics-file", "{}", "--net-metrics-file is set"));
    CHECK(!reads("-q", "--net-levels-file {}", "--net-levels-file is set"));
}

TEST(NetSweepPlan_WritesTheServerCommandLine) {
    NetSweepPlan plan;
    REQUIRE(Reads(Whole, plan));
    NetSweepValues values(NetAllocator());
    REQUIRE(TryMakeNetSweepValues(plan, &plan.axes[0], 0, values));
    Array<String> arguments(NetAllocator());
    REQUIRE(AppendNetSweepServerArguments(
        plan, values.View(), {.port = 7801, .metrics = "o ut/m.jsonl", .levels = "l.json"},
        arguments));
    // 값에 빈칸이 있어도 인자 하나다. 도구가 정하는 것이 뒤에 와서 이긴다.
    CHECK(Is(arguments, {"--serve",
                         "--scene",
                         "steady",
                         "--connections",
                         "1",
                         "--actors",
                         "1000",
                         "--rate=60 Hz",
                         "--x",
                         "60 Hz",
                         "--set=a.fast=true",
                         "--set",
                         "net.rate.max=64000",
                         "--set=net.session.max_players=1",
                         "--set=net.session.max_pending=1",
                         "--set=net.handshake.prefix_rate=100000",
                         "--set=net.handshake.prefix_burst=100000",
                         "--set=net.handshake.cookie_rate=1000000",
                         "--set=net.handshake.cookie_threshold=65536",
                         "--set=net.metrics.interval_ms=1000",
                         "--set=net.metrics.samples=true",
                         "--set=net.server.port=7801",
                         "--set=net.metrics.file=o ut/m.jsonl",
                         "--set=net.levels.file=l.json",
                         "--exit-on-input-end"}));
}

TEST(NetSweepArguments_NeedAPlanAndAFolder) {
    const auto parse = [](std::initializer_list<StringView> texts, StringView& rejected) noexcept {
        Array<StringView> arguments(NetAllocator());
        for (const StringView text : texts) {
            CHECK(arguments.TryPushBack(text));
        }

        CHECK(IsNetSweep(arguments.View()) ==
              (texts.size() != 0 && *texts.begin() == StringView("--sweep")));
        return ParseNetSweepArguments(arguments.View(), rejected);
    };
    StringView rejected;
    auto parsed = parse({"--sweep", "p.json5", "--out", "o", "--commit", "abc"}, rejected);
    REQUIRE(parsed);
    CHECK(parsed.Value().planPath == StringView("p.json5"));
    CHECK(parsed.Value().outputPath == StringView("o"));
    CHECK(parsed.Value().commit == StringView("abc"));
    CHECK(!parse({"--sweep", "p"}, rejected) && rejected == StringView("--out"));
    CHECK(!parse({"--out", "p"}, rejected) && rejected == StringView("--sweep"));
    CHECK(!parse({"--sweep", "p", "--out"}, rejected) && rejected == StringView("--out"));
    CHECK(!parse({"--sweep", "p", "--sweep", "p"}, rejected) && rejected == StringView("--sweep"));
    CHECK(!parse({"--sweep", "p", "--count", "3"}, rejected) && rejected == StringView("--count"));
}

// 서버가 실제로 쓴 줄이다. 표본만 줄였다.
constexpr StringView RealLine =
    R"({"v":1,"time":"2027-01-01T04:33:08.153Z","run":"4ef1921480d21a0e","seq":1,"seconds":1.0329,)"
    R"("server":{"name":"","port":7791,"world":"NetLoad","build":"b1","configuration":"Debug",)"
    R"("tick_rate":30,"workers":9,"max_players":8,"bots":0},"players":8,"connections":8,)"
    R"("objects":525,"tick":{"duration_ms":{"p50":1.7611,"p99":2.2888,"max":2.2888},)"
    R"("network_ms":{"p50":1.3107,"p99":1.8679,"max":1.8679},"hz":30.0123,"count":3,)"
    R"("overrun":1,"dropped":2},"cpu":{"process_s":0.0781,"lane_s":0.0053,"network_s":0.0733,)"
    R"("stage":{"receive.socket":0.0009,"receive.process":0.0031,"send.prepare":0.009,)"
    R"("send.capture":0.0033,"send.judge":0.0122,"send.apply":0.0034,"send.share":0.0,)"
    R"("send.write":0.0338,"send.flush":0.0052,"send.finish":0.0025}},)"
    R"("memory":{"net_bytes":13395224,"process_bytes":71229440},)"
    R"("traffic":{"sent_datagrams":256,"recv_datagrams":247,"sent_bytes":168504,)"
    R"("recv_bytes":11004,"sent_wire_bytes":175672,"recv_wire_bytes":17920,"rpcs_received":0},)"
    R"("conn":{"sent_bps":{"mean":170074.9824,"p50":178036.9688,"p95":192566.7969,)"
    R"("max":192566.7969},"starved":{"p50":0.0,"p95":0.0,"max":3.0}},)"
    R"("join":{"accepted":2,"sync_ms":{"count":2,"p50":5.0,"p95":7.5,"max":7.5}},)"
    R"("samples":{"tick_ms":[2.2812,2.2176,2.2888],"network_ms":[1.7749,1.8679,1.5901]},)"
    R"("faults":{"session.close.timeout":4,"session.close.quit":1,"socket.send_failed":9}})";

TEST(NetSweepWindow_ReadsTheLineOfAServer) {
    Array<NetSweepWindow> windows(NetAllocator());
    StringBuilder<> text(NetAllocator());
    REQUIRE(text.TryAppendFormat("\n{}\n{}", RealLine, RealLine));
    auto read = AppendNetSweepWindows(text.View(), windows);
    // 줄바꿈이 없는 마지막 줄은 아직 쓰는 중이다.
    REQUIRE(read && windows.Size() == 1);
    CHECK(read.Value() == RealLine.ByteCount() + 2);
    const NetSweepWindow& window = windows[0];
    CHECK(window.run == 0x4ef1921480d21a0e && window.sequence == 1 && !window.isFinal);
    CHECK(window.seconds == 1.0329 && window.build.View() == StringView("b1"));
    CHECK(window.configuration.View() == StringView("Debug") && window.tickRate == 30);
    CHECK(window.workers == 9 && window.maxPlayers == 8 && window.connections == 8);
    CHECK(window.objects == 525 && window.ticks == 3);
    CHECK(window.overrunTicks == 1 && window.droppedTicks == 2);
    CHECK(window.tickMs.Size() == 3 && window.tickMs[1] == 2.2176F);
    CHECK(window.networkMs.Size() == 3 && window.networkMs[2] == 1.5901F);
    CHECK(window.processSeconds == 0.0781 && window.laneSeconds == 0.0053);
    CHECK(window.networkSeconds == 0.0733);
    CHECK(window.stageSeconds[static_cast<usize>(NetStage::SendJudge)] == 0.0122);
    CHECK(window.netBytes == 13'395'224 && window.processBytes == 71'229'440);
    CHECK(window.sentDatagrams == 256 && window.receivedDatagrams == 247);
    CHECK(window.sentWireBytes == 175'672 && window.receivedWireBytes == 17'920);
    CHECK(window.sentBpsP95 == 192'566.7969 && window.starvedMost == 3.0);
    CHECK(window.joins == 2 && window.syncMsP95 == 7.5);
    CHECK(window.closes[static_cast<usize>(NetCloseReason::Timeout)] == 4);
    CHECK(window.closes[static_cast<usize>(NetCloseReason::Quit)] == 1);
    CHECK(window.closes[static_cast<usize>(NetCloseReason::Kicked)] == 0);

    // 연결도 접속도 없던 묶음이다.
    String empty(NetAllocator());
    REQUIRE(empty.TryAssign(RealLine) && empty.TryAppend("\n"));
    REQUIRE(empty.TryReplace("\"conn\"", "\"none\"") && empty.TryReplace("\"join\"", "\"gone\""));
    windows.Clear();
    REQUIRE(AppendNetSweepWindows(empty.View(), windows));
    REQUIRE(windows.Size() == 1);
    CHECK(isnan(windows[0].sentBpsP95) && isnan(windows[0].starvedMost));
    CHECK(windows[0].joins == 0 && isnan(windows[0].syncMsP95));
}

TEST(NetSweepWindow_RefusesAnotherFormat) {
    const struct {
        StringView from;
        StringView to;
    } changes[] = {{"\"v\":1", "\"v\":2"},         {"\"samples\"", "\"sample\""},
                   {"\"process_s\":0.0781,", ""},  {"\"count\":3,\"", "\"count\":-3,\""},
                   {"\"run\":\"4", "\"run\":\"x"}, {"\"tick_rate\":30", "\"tick_rate\":\"30\""},
                   {"[2.2812", "[null"},           {"}}", "}"}};
    for (const auto& change : changes) {
        String line(NetAllocator());
        REQUIRE(line.TryAssign(RealLine));
        auto replaced = line.TryReplace(change.from, change.to);
        REQUIRE(replaced && line.View() != RealLine && line.TryAppend("\n"));
        Array<NetSweepWindow> windows(NetAllocator());
        auto read = AppendNetSweepWindows(line.View(), windows);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }
}

namespace {

NetSweepWindow Window(uint64 sequence, double seconds = 1.0) noexcept {
    NetSweepWindow window;
    window.sequence = sequence;
    window.seconds = seconds;
    window.ticks = 2;
    CHECK(window.tickMs.TryPushBack(1.0F) && window.tickMs.TryPushBack(2.0F));
    CHECK(window.networkMs.TryPushBack(0.5F) && window.networkMs.TryPushBack(0.25F));
    return window;
}

bool IsNear(double value, double expected) noexcept {
    return fabs(value - expected) < 1e-9;
}

double Named(Span<const NetSweepMetric> metrics, const NetSweepNumbers& numbers,
             StringView name) noexcept {
    CHECK(metrics.Size() == numbers.Size());
    for (usize index = 0; index < metrics.Size(); ++index) {
        if (metrics[index].name == name) {
            return numbers[index];
        }
    }

    CHECK(false);
    return -1.0;
}

} // namespace

TEST(NetSweepWindow_PicksARangeWithoutGaps) {
    Array<NetSweepWindow> windows(NetAllocator());
    Span<const NetSweepWindow> picked;
    const auto pick = [&](const NetSweepRange& range) noexcept {
        return PickNetSweepWindows(windows.View(), range, picked);
    };
    CHECK(pick({.first = 2, .seconds = 2.0}) == NetSweepPick::Waiting);
    for (const uint64 sequence : {0, 1, 2}) {
        REQUIRE(windows.TryPushBack(Window(sequence)));
    }

    CHECK(pick({.first = 2, .seconds = 2.0}) == NetSweepPick::Waiting);
    REQUIRE(windows.TryPushBack(Window(3, 4.0)) && windows.TryPushBack(Window(4)));
    // 멈춤으로 길어진 묶음도 그 길이만큼 친다.
    REQUIRE(pick({.first = 2, .seconds = 2.0}) == NetSweepPick::Ready);
    CHECK(picked.Size() == 2 && picked[0].sequence == 2);
    REQUIRE(pick({.first = 1, .last = 4}) == NetSweepPick::Ready);
    CHECK(picked.Size() == 4 && picked[3].sequence == 4);
    CHECK(pick({.first = 1, .last = 5}) == NetSweepPick::Waiting);

    REQUIRE(windows.TryPushBack(Window(6)));
    CHECK(pick({.first = 4, .last = 7}) == NetSweepPick::Missing);
    CHECK(pick({.first = 5}) == NetSweepPick::Missing);
    REQUIRE(pick({.first = 6}) == NetSweepPick::Ready);
    windows.Last().ticks = 3;
    CHECK(pick({.first = 6}) == NetSweepPick::Unsampled);
    windows.Last().ticks = 2;
    REQUIRE(windows.Last().tickMs.TryPushBack(3.0F));
    CHECK(pick({.first = 6}) == NetSweepPick::Unsampled);
    REQUIRE(windows.Last().tickMs.TryResize(2));
    windows.Last().networkMs.Clear();
    CHECK(pick({.first = 6}) == NetSweepPick::Unsampled);
}

TEST(NetSweepWindow_AddsUpEveryServer) {
    Array<NetSweepWindow> first(NetAllocator());
    Array<NetSweepWindow> second(NetAllocator());
    NetSweepWindow window = Window(1);
    window.connections = 10;
    window.processSeconds = 0.5;
    window.networkSeconds = 0.2;
    window.laneSeconds = 0.1;
    window.netBytes = 3u << 20;
    window.processBytes = 50u << 20;
    window.sentWireBytes = 1'000;
    window.receivedWireBytes = 100;
    window.sentDatagrams = 20;
    window.receivedDatagrams = 10;
    window.sentBpsP95 = 900.0;
    window.starvedMost = 1.0;
    window.workers = 4;
    window.objects = 10;
    REQUIRE(first.TryPushBack(Move(window)));
    window = Window(2, 3.0);
    window.connections = 10;
    window.processSeconds = 1.5;
    window.netBytes = 2u << 20;
    window.processBytes = 60u << 20;
    window.sentWireBytes = 3'000;
    window.sentBpsP95 = 700.0;
    window.starvedMost = 2.0;
    window.overrunTicks = 1;
    window.objects = 5;
    REQUIRE(first.TryPushBack(Move(window)));
    window = Window(9, 4.0);
    window.connections = 30;
    window.processSeconds = 4.0;
    window.netBytes = 1u << 20;
    window.workers = 6;
    window.objects = 30;
    window.tickMs[0] = 50.0F;
    REQUIRE(second.TryPushBack(Move(window)));

    const Span<const NetSweepWindow> servers[] = {first.View(), second.View()};
    NetSweepNumbers numbers(NetAllocator());
    REQUIRE(MeasureNetSweepSteady(NetSweepSpans(servers), 0.75, numbers));
    const auto value = [&](StringView name) noexcept {
        return Named(NetSweepSteadyMetrics(), numbers, name);
    };
    CHECK(IsNear(value("cpu_cores"), 2.0 / 4.0 + 1.0));
    CHECK(IsNear(value("network_cores"), 0.05) && IsNear(value("lane_cores"), 0.025));
    // 모든 서버의 tick 여섯을 모은 것이다: 1 1 2 2 2 50
    CHECK(value("tick_p50_ms") == 2.0 && value("tick_p99_ms") == 50.0);
    CHECK(value("tick_max_ms") == 50.0 && value("network_p50_ms") == 0.25);
    CHECK(value("network_max_ms") == 0.5);
    // 서버마다 가장 많았을 때를 더한다.
    CHECK(value("net_mib") == 4.0 && value("process_mib") == 60.0);
    // 연결·초는 10 x 1 + 10 x 3 + 30 x 4다.
    CHECK(IsNear(value("sent_bps_per_connection"), 4'000.0 * 8.0 / 160.0));
    CHECK(IsNear(value("received_bps_per_connection"), 100.0 * 8.0 / 160.0));
    CHECK(IsNear(value("sent_packets_per_connection"), 20.0 / 160.0));
    CHECK(IsNear(value("received_packets_per_connection"), 10.0 / 160.0));
    CHECK(value("sent_bps_p95_worst_window") == 900.0 && value("starved_most") == 2.0);
    CHECK(value("ticks") == 6.0 && value("overrun_ticks") == 1.0 && value("dropped_ticks") == 0.0);
    CHECK(value("workers") == 6.0 && value("other_cpu_cores") == 0.75);
    CHECK(value("objects") == 40.0);

    // 지표에 없던 것은 0이 아니라 모르는 것이다.
    const NetSweepWindow alone = Window(1);
    const Span<const NetSweepWindow> one[] = {Span<const NetSweepWindow>(&alone, 1)};
    REQUIRE(MeasureNetSweepSteady(NetSweepSpans(one), 0.75, numbers));
    CHECK(isnan(value("sent_bps_p95_worst_window")) && isnan(value("starved_most")));
}

TEST(NetSweepWindow_CutsTheEndsWithoutJoins) {
    Array<NetSweepWindow> windows(NetAllocator());
    for (const uint64 sequence : {1, 2, 3, 4, 5, 6, 7}) {
        REQUIRE(windows.TryPushBack(Window(sequence)));
    }

    // 접속이 하나도 없으면 자를 데를 모른다.
    CHECK(TrimNetSweepJoin(windows.View()).Size() == 7);
    CHECK(TrimNetSweepJoin({}).IsEmpty());
    windows[2].connections = 1; // 아직 받아들이지 않았다
    windows[3].joins = 2;
    for (usize index = 3; index < windows.Size(); ++index) {
        windows[index].connections = 3;
    }

    Span<const NetSweepWindow> cut = TrimNetSweepJoin(windows.View());
    REQUIRE(cut.Size() == 2);
    CHECK(cut[0].sequence == 3 && cut[1].sequence == 4);
    // 마지막 접속의 처음 상태를 다 보낸 묶음까지다.
    windows[5].syncMsP95 = 4.0;
    cut = TrimNetSweepJoin(windows.View());
    REQUIRE(cut.Size() == 4);
    CHECK(cut[3].sequence == 6);
    windows[6].joins = 1;
    windows[0].joins = 1;
    CHECK(TrimNetSweepJoin(windows.View()).Size() == 7);
}

TEST(NetSweepWindow_TakesTheSteadyCostOffTheJoins) {
    // 연결·초는 2 x (0 + 4) / 2 + 1 x (4 + 8) / 2 = 10이다.
    NetSweepWindow joining[] = {Window(1, 2.0), Window(2, 1.0)};
    joining[0].joins = 4;
    joining[0].connections = 4;
    joining[0].objects = 70;
    joining[0].workers = 3;
    joining[0].processSeconds = 1.0;
    joining[0].sentWireBytes = 10'000;
    joining[0].syncMsP95 = 12.0;
    joining[0].droppedTicks = 1;
    joining[1].joins = 4;
    joining[1].connections = 8;
    joining[1].processSeconds = 0.5;
    joining[1].sentWireBytes = 5'000;
    // 연결·초 40이다. 같은 길이로 맞추면 0.6초고, 연결·초를 맞추면 0.25초와 1000 byte다.
    NetSweepWindow after = Window(5, 5.0);
    after.connections = 8;
    after.processSeconds = 1.0;
    after.sentWireBytes = 4'000;
    after.tickMs[0] = 80.0F;
    const Span<const NetSweepWindow> during[] = {Span<const NetSweepWindow>(joining)};
    const Span<const NetSweepWindow> rest[] = {Span<const NetSweepWindow>(&after, 1)};
    NetSweepNumbers numbers(NetAllocator());
    REQUIRE(MeasureNetSweepJoin(NetSweepSpans(during), NetSweepSpans(rest), 1.5, 0.0, numbers));
    const auto value = [&](StringView name) noexcept {
        return Named(NetSweepJoinMetrics(), numbers, name);
    };
    CHECK(value("join_seconds") == 1.5 && value("joins") == 8.0);
    CHECK(value("measured_seconds") == 3.0);
    CHECK(value("objects") == 70.0 && value("workers") == 3.0);
    CHECK(value("tick_p99_ms") == 2.0 && value("tick_max_ms") == 2.0);
    CHECK(value("sync_p95_ms_worst_window") == 12.0 && value("dropped_ticks") == 1.0);
    CHECK(IsNear(value("cpu_ms_per_join_least"), (1.5 - 0.6) * 1'000.0 / 8.0));
    CHECK(IsNear(value("cpu_ms_per_join_most"), (1.5 - 0.25) * 1'000.0 / 8.0));
    CHECK(IsNear(value("sent_bytes_per_join"), (15'000.0 - 1'000.0) / 8.0));
}

TEST(NetSweepWindow_MeasuresTheJoinsOfEveryServer) {
    // 같은 때에 잰 두 서버다. 잰 길이는 더하지 않고 가장 긴 것이다.
    NetSweepWindow first[] = {Window(1, 2.0), Window(2, 1.0)};
    first[0].joins = 2;
    first[1].joins = 1;
    NetSweepWindow second = Window(1, 2.5);
    second.joins = 3;
    const Span<const NetSweepWindow> during[] = {Span<const NetSweepWindow>(first),
                                                 Span<const NetSweepWindow>(&second, 1)};
    NetSweepNumbers numbers(NetAllocator());
    REQUIRE(MeasureNetSweepJoin(NetSweepSpans(during), {}, 1.5, 0.0, numbers));
    CHECK(Named(NetSweepJoinMetrics(), numbers, "measured_seconds") == 3.0);
    CHECK(Named(NetSweepJoinMetrics(), numbers, "joins") == 6.0);
}

TEST(NetSweepWindow_TellsWhenTheBudgetIsGone) {
    NetSweepWindow window = Window(1);
    window.ticks = 1'000;
    window.overrunTicks = 1;
    window.stageSeconds[3] = 0.5;
    window.stageSeconds[7] = 0.75;
    const Span<const NetSweepWindow> servers[] = {Span<const NetSweepWindow>(&window, 1)};
    // 천에 하나까지는 OS의 탓일 수 있다.
    CHECK(!ReadNetSweepLoad(NetSweepSpans(servers)).IsOver());
    CHECK(ReadNetSweepLoad(NetSweepSpans(servers)).longestStage == 7);
    window.overrunTicks = 2;
    CHECK(ReadNetSweepLoad(NetSweepSpans(servers)).IsOver());
    window.overrunTicks = 0;
    window.droppedTicks = 1;
    CHECK(ReadNetSweepLoad(NetSweepSpans(servers)).IsOver());
}

TEST(NetSweepWindow_FindsTheMedian) {
    double odd[] = {5.0, 1.0, 3.0};
    double even[] = {4.0, 1.0, 2.0, 9.0};
    double unknown[] = {4.0, platform::PlatformMath::QuietNaN<double>(), 2.0};
    CHECK(MedianOf(Span<double>(odd)) == 3.0 && MedianOf(Span<double>(even)) == 3.0);
    CHECK(isnan(MedianOf(Span<double>(unknown))) && isnan(MedianOf({})));
}

} // namespace net_sweep_tests_file
} // namespace rocks::net::test
