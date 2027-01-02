#include "../../AssetDatabase/Tests/MemoryFileSystem.h"

#include <Base/InitializerList.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <NetBotTool/NetSweep.h>
#include <NetReplication/NetLevelRoster.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 서버와 봇을 띄워 재는 차례와 판정, 점과 축을 도는 차례다(Docs/Design/GameNetworking 7.59절).
// 시각과 프로세스는 가짜이고 파일은 메모리에 있다.
namespace rocks::net::test {
namespace net_sweep_run_tests_file {
namespace {

using asset_database_test::MemoryFileSystem;
using asset_database_test::MemoryRoot;

constexpr uint64 SecondNs = 1'000'000'000;
constexpr uint64 Never = ~uint64{0};

// 서버 하나와 그 봇들이 하는 일이다. 시각은 프로세스가 뜬 때부터의 초다.
struct Script {
    // 서버
    bool isComplete = true;
    uint64 dies = Never;
    uint32 serverExit = 0;
    bool ignoresEnd = false;
    bool cannotStart = false;
    uint64 skips = Never; // 이 번호의 묶음을 빠뜨린다
    bool losesSample = false;
    bool mixesRuns = false;
    uint64 silentAfter = Never;
    uint32 tickRate = 60;
    uint32 seatsMissing = 0;
    uint32 overrun = 0;
    uint32 dropped = 0;
    uint64 loses = Never; // 이때부터 연결이 하나 적다
    bool floods = false;  // 출력이 끝나지 않는다
    uint64 joinsFrom = 0; // 이 번호의 묶음부터 연결과 접속이 있다
    StringView closes = {};
    StringView build = "b1";
    StringView garbage = {};

    // 봇
    uint32 joinSeconds = 2;
    uint32 missing = 0; // 끝내 붙지 못하는 수
    StringView reason = {};
    uint64 reasonAt = 0;
    uint32 errors = 0;
    // 늦은 차례의 백분율과 그것이 이어지는 동안이다. 1초에 차례가 1000이다.
    double late = 0.0;
    uint64 lateUntil = Never;
    uint64 stalls = Never; // 이때 한 차례가 크게 늦는다
    uint64 travels = Never;
    uint64 quietAfter = Never;
    StringView failure = {};
    uint64 botsEnd = Never;
    uint32 botExit = 0;
    bool botsStay = false;

    double otherCores = 0.1;
    // 봇이 뜬 때부터 이때까지만 otherCores다. 뒤에는 0.1이다.
    uint64 otherUntil = Never;
};

struct Scratch {
    Scratch() noexcept {
        CHECK((files.Ready() && root.TryAppendFormat("{}/sweep", MemoryRoot)));
    }

    String Read(StringView name) noexcept {
        StringBuilder<> path(NetAllocator());
        CHECK(path.TryAppendFormat("{}/{}", root.View(), name));
        Array<uint8> bytes(NetAllocator());
        bool existed = false;
        CHECK(ReadWholeFile(files, path.View(), 1u << 24, bytes, existed) && existed);
        String text(NetAllocator());
        CHECK(
            text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
        return text;
    }

    MemoryFileSystem files{NetAllocator(), MemoryRoot};
    StringBuilder<> root{NetAllocator()};
};

struct FakeSystem;

// 가짜 프로세스 하나가 하는 일이다. 자식 객체보다 오래 산다.
struct FakeProcess {
    FakeSystem* system = nullptr;
    const Script* script = nullptr;
    Array<String> arguments{NetAllocator()};
    uint64 processors = 0;
    bool isServer = false;
    uint64 run = 0;
    uint64 startNs = 0;
    uint64 closedNs = Never;
    uint64 endedNs = Never;
    uint32 code = 0;
    bool isKilled = false;
    bool isGone = false; // 자식 객체가 없어졌다
    uint64 stepped = 0;  // 지난 초
    uint32 connections = 0;
    double coresUsed = 0.0;
    double lateTurns = 0.0;
    String output{NetAllocator()};

    StringView Argument(StringView prefix) const noexcept {
        for (usize index = 0; index < arguments.Size(); ++index) {
            const StringView text = arguments[index].View();
            if (text == prefix) {
                return arguments[index + 1].View();
            }

            if (prefix.ByteCount() != 0 && text.StartsWith(prefix) &&
                prefix.Data()[prefix.ByteCount() - 1] == '=') {
                return text.SliceBytes(prefix.ByteCount(), text.ByteCount() - prefix.ByteCount());
            }
        }

        return {};
    }

    uint32 Number(StringView prefix) const noexcept {
        auto read = TryParseUInt32(Argument(prefix));
        return read ? read.Value() : 0;
    }

    uint64 RunningNs() const noexcept;
    void End(uint32 exitCode) noexcept;
    void Step() noexcept;
    void StepServer() noexcept;
    void StepBots() noexcept;
    void WriteWindow(uint64 sequence) noexcept;
    void Append(StringView path, StringView text) noexcept;
};

class FakeChild final : public NetSweepChild {
public:
    explicit FakeChild(FakeProcess& process) noexcept : process_(process) {
    }

    ~FakeChild() noexcept override {
        process_.isGone = true;
    }

    bool HasExited(uint32& code) noexcept override {
        code = process_.code;
        return process_.endedNs != Never;
    }

    usize Read(Span<char> out) noexcept override {
        if (process_.isServer && process_.script->floods) {
            out[0] = '.';
            return 1;
        }

        const usize bytes =
            out.Size() < process_.output.ByteCount() ? out.Size() : process_.output.ByteCount();
        for (usize index = 0; index < bytes; ++index) {
            out[index] = process_.output.View().Data()[index];
        }

        String rest(NetAllocator());
        CHECK(rest.TryAssign(
            process_.output.View().SliceBytes(bytes, process_.output.ByteCount() - bytes)));
        process_.output = Move(rest);
        return bytes;
    }

    void CloseInput() noexcept override;
    void Kill() noexcept override;
    bool TryCpuTime(uint64& nanoseconds) noexcept override;

private:
    FakeProcess& process_;
};

struct FakeSystem final : public NetSweepSystem {
    uint64 NowNs() noexcept override {
        return nowNs;
    }

    void Pause(uint32 milliseconds) noexcept override {
        const uint64 sleptNs = uint64{milliseconds} * 1'000'000;
        double other = 0.25;
        if (!processes.IsEmpty()) {
            const FakeProcess& last = *processes.Last();
            const bool isBusy =
                last.script->otherUntil == Never ||
                (!last.isServer && last.RunningNs() < last.script->otherUntil * SecondNs);
            other = isBusy ? last.script->otherCores : 0.1;
        }

        otherNs += other * static_cast<double>(sleptNs);
        nowNs += sleptNs;
        for (const UniquePtr<FakeProcess>& process : processes) {
            process->Step();
        }

        // 폴더가 그 이름을 차지하면 결과를 쓸 수 없다.
        if (!blockedPath.IsEmpty() && nowNs < blockedUntilNs) {
            CHECK(
                platform::MakeDirectoryTree(Files(), blockedPath.Data(), blockedPath.ByteCount()));
        } else if (!blockedPath.IsEmpty()) {
            (void)platform::DeleteDirectoryTree(Files(), blockedPath.Data(),
                                                blockedPath.ByteCount());
            blockedPath = {};
        }
    }

    Result<UniquePtr<NetSweepChild>> TryStart(const NetSweepLaunch& launch) noexcept override {
        using Started = Result<UniquePtr<NetSweepChild>>;
        auto made = UniquePtr<FakeProcess>::TryMake(NetAllocator());
        CHECK(made);
        FakeProcess& process = *made.Value();
        process.system = this;
        process.startNs = nowNs;
        process.processors = launch.processors;
        process.isServer = launch.program == StringView("server");
        CHECK(process.isServer || launch.program == StringView("bots"));
        servers += process.isServer ? 1 : 0;
        // 봇은 그때 도는 서버의 것을 쓴다.
        const usize chosen = (servers - 1) / serversPerRun;
        process.script = &scripts[chosen < scripts.Size() ? chosen : scripts.Size() - 1];
        process.run = 0xABC0 + servers;
        for (const String& argument : launch.arguments) {
            String copy(NetAllocator());
            CHECK(copy.TryAssign(argument.View()) && process.arguments.TryPushBack(Move(copy)));
        }

        if (process.isServer && process.script->cannotStart) {
            return Started::Failure(ErrorCode::NotFound);
        }

        process.connections = process.isServer ? process.Number("--set=net.session.max_players=")
                                               : process.Number("--count");
        CHECK(processes.TryPushBack(Move(made.Value())));
        auto child = UniquePtr<FakeChild>::TryMake(NetAllocator(), *processes.Last());
        CHECK(child);
        return Started::Success(UniquePtr<NetSweepChild>(Move(child.Value())));
    }

    bool TryCpuTimes(uint64& machineNs, uint64& ownNs) noexcept override {
        ownNs = nowNs / 100;
        double busy = static_cast<double>(ownNs);
        for (const UniquePtr<FakeProcess>& process : processes) {
            busy += static_cast<double>(process->RunningNs()) * process->coresUsed;
        }

        machineNs = static_cast<uint64>(busy + otherNs);
        return knowsCpu;
    }

    bool IsStopRequested() noexcept override {
        return nowNs >= stopsNs;
    }

    platform::FileSystem& Files() noexcept override {
        return *files;
    }

    void Say(StringView line) noexcept override {
        CHECK(said.TryAppend(line) && said.TryAppend("\n"));
    }

    // 모든 프로세스가 끝났고 아무도 쥐고 있지 않다.
    bool HasCleanedUp() const noexcept {
        bool isClean = true;
        for (const UniquePtr<FakeProcess>& process : processes) {
            isClean = isClean && process->endedNs != Never && process->isGone;
        }

        return isClean;
    }

    platform::FileSystem* files = nullptr;
    Array<UniquePtr<FakeProcess>> processes{NetAllocator()};
    Span<const Script> scripts;
    usize serversPerRun = 1;
    usize servers = 0;
    uint64 nowNs = SecondNs;
    uint64 stopsNs = Never;
    double otherNs = 0.0;
    bool knowsCpu = true;
    StringView blockedPath;
    uint64 blockedUntilNs = 0;
    StringBuilder<> said{NetAllocator()};
};

void FakeChild::CloseInput() noexcept {
    process_.closedNs = process_.closedNs == Never ? process_.system->nowNs : process_.closedNs;
}

void FakeChild::Kill() noexcept {
    process_.isKilled = true;
    process_.End(0xFFFF'FFFF);
}

bool FakeChild::TryCpuTime(uint64& nanoseconds) noexcept {
    nanoseconds =
        static_cast<uint64>(static_cast<double>(process_.RunningNs()) * process_.coresUsed);
    return true;
}

uint64 FakeProcess::RunningNs() const noexcept {
    return (endedNs != Never ? endedNs : system->nowNs) - startNs;
}

void FakeProcess::End(uint32 exitCode) noexcept {
    if (endedNs == Never) {
        endedNs = system->nowNs;
        code = exitCode;
    }
}

void FakeProcess::Append(StringView path, StringView text) noexcept {
    platform::File file;
    CHECK(
        file.Open(system->Files(), path.Data(), path.ByteCount(), platform::FileOpenMode::Append));
    CHECK(file.WriteAll(text.Data(), text.ByteCount()).status);
    CHECK(file.Close());
}

void FakeProcess::Step() noexcept {
    if (endedNs == Never) {
        coresUsed = isServer ? 0.5 : 0.25;
        isServer ? StepServer() : StepBots();
    }
}

void FakeProcess::WriteWindow(uint64 sequence) noexcept {
    const double ticks = 2.0;
    const bool isLong = script->losesSample;
    const bool hasJoins = sequence >= script->joinsFrom;
    StringBuilder<> line(NetAllocator());
    CHECK(line.TryAppendFormat(
        "{{\"v\":1,\"run\":\"{:016x}\",\"seq\":{},\"seconds\":1.0,\"server\":{{\"build\":\"{}\","
        "\"configuration\":\"Debug\",\"tick_rate\":{},\"workers\":4,\"max_players\":{}}},"
        "\"connections\":{},\"objects\":1000,\"tick\":{{\"count\":{},\"overrun\":{},"
        "\"dropped\":{}}},",
        run + (script->mixesRuns ? 1 : 0), sequence, script->build, script->tickRate,
        connections - script->seatsMissing,
        hasJoins ? connections - (sequence >= script->loses ? 1 : 0) : 0, isLong ? 3 : 2,
        script->overrun, script->dropped));
    CHECK(
        line.TryAppend("\"cpu\":{\"process_s\":0.5,\"lane_s\":0.1,\"network_s\":0.2,\"stage\":{"));
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        CHECK(line.TryAppendFormat("{}\"{}\":{}", stage == 0 ? StringView() : StringView(","),
                                   NetStageNames[stage], stage == 4 ? 1 : 0));
    }

    CHECK(line.TryAppendFormat(
        "}}}},\"memory\":{{\"net_bytes\":1048576,\"process_bytes\":2097152}},\"traffic\":{{"
        "\"sent_datagrams\":10,\"recv_datagrams\":5,\"sent_wire_bytes\":1000,"
        "\"recv_wire_bytes\":100}},\"join\":{{\"accepted\":{}}},\"samples\":{{\"tick_ms\":[{},{}],"
        "\"network_ms\":[0.5,0.25]}}{}{}{}}}\n",
        hasJoins ? 1 : 0, static_cast<double>(sequence) + 1.0, ticks,
        script->closes.IsEmpty() ? StringView() : StringView(",\"faults\":{\"session.close."),
        script->closes, script->closes.IsEmpty() ? StringView() : StringView("\":1}")));
    Append(Argument("--set=net.metrics.file="), line.View());
}

void FakeProcess::StepServer() noexcept {
    const uint64 second = RunningNs() / SecondNs;
    if (second >= script->dies) {
        CHECK(output.TryAppend("dying\n"));
        End(3);
        return;
    }

    if (closedNs != Never && !script->ignoresEnd) {
        CHECK(output.TryAppend("bye\n"));
        End(script->serverExit);
        return;
    }

    if (second == stepped) {
        return;
    }

    if (stepped == 0) {
        NetLevelRoster roster;
        roster.run = run;
        roster.worldNumber = 1;
        roster.sequence = 1;
        roster.isComplete = script->isComplete;
        StringBuilder<> text(NetAllocator());
        CHECK(WriteNetLevelRoster(roster, text));
        const StringView view = text.View();
        CHECK(WriteFileAtomically(
            system->Files(), NetAllocator(), Argument("--set=net.levels.file="),
            Span<const uint8>(reinterpret_cast<const uint8*>(view.Data()), view.ByteCount())));
    }

    if (!script->garbage.IsEmpty()) {
        Append(Argument("--set=net.metrics.file="), script->garbage);
    } else if (stepped != script->skips && second <= script->silentAfter) {
        WriteWindow(stepped);
    }

    stepped = second;
}

void FakeProcess::StepBots() noexcept {
    const uint64 second = RunningNs() / SecondNs;
    const bool isLeaving = closedNs != Never;
    const bool isEnding = second >= script->botsEnd || (isLeaving && !script->botsStay);
    if (second == stepped && !isEnding) {
        return;
    }

    stepped = second;
    const bool hasJoined = second >= script->joinSeconds;
    const bool isClosed = !script->reason.IsEmpty() && second >= script->reasonAt;
    const uint32 playing =
        hasJoined && !isEnding ? connections - script->missing - (isClosed ? 1 : 0) : 0;
    lateTurns += second <= script->lateUntil ? script->late * 10.0 : 0.0;
    StringBuilder<> line(NetAllocator());
    CHECK(line.TryAppendFormat(
        "something else\n{{\"v\":1,\"time_s\":{},\"playing\":{},\"errors\":{},\"travels\":{},"
        "\"turns\":{},\"late_turns\":{},\"stalled_turns\":{},\"longest_late_ms\":7.5,"
        "\"reasons\":{{{}{}{}}}{}{}{}}}\n",
        second, playing, script->errors, second >= script->travels ? 1 : 0, second * 1'000,
        static_cast<uint64>(lateTurns), second >= script->stalls ? 1 : 0,
        isClosed ? StringView("\"") : StringView(), isClosed ? script->reason : StringView(),
        isClosed ? StringView("\":1") : StringView(),
        script->failure.IsEmpty() ? StringView() : StringView(",\"failure\":\""), script->failure,
        script->failure.IsEmpty() ? StringView() : StringView("\"")));
    if (second <= script->quietAfter) {
        CHECK(output.TryAppend(line.View()));
    }

    if (isEnding) {
        End(script->botExit);
    }
}

// 연결 10, 객체 500, 준비 1초, 측정 3초다.
void MakePlan(NetSweepPlan& plan, StringView more = {}) noexcept {
    StringBuilder<> text(NetAllocator());
    StringBuilder<> why(NetAllocator());
    CHECK(text.TryAppendFormat(
        "{{server: {{program: 'NetBench', port: 9000}}, base: {{connections: 10, actors: 500, "
        "tickRate: 60, workers: 4}}, pass: {{actors: '-a {{}}', tickRate: '-t {{}}', "
        "workers: '-w {{}}'}}, warmSeconds: 1, measureSeconds: 3, {}}}",
        more));
    CHECK(TryReadNetSweepPlan(text.View(), plan, why));
    CHECK(why.IsEmpty());
}

// 한 번만 재는 시험이다.
struct RunBed {
    explicit RunBed(const Script& with, StringView more = {}) noexcept : script(with) {
        MakePlan(plan, more);
        system.files = &scratch.files;
        system.scripts = Span<const Script>(&script, 1);
        CHECK(platform::MakeDirectoryTree(scratch.files, scratch.root.View().Data(),
                                          scratch.root.ByteCount()));
        CHECK(TryMakeNetSweepValues(plan, nullptr, 0, values));
        CHECK(prefix.TryAppendFormat("{}/0-1-1", scratch.root.View()));
    }

    NetSweepVerdict Run() noexcept {
        const NetSweepRunDesc desc{.plan = &plan,
                                   .values = values.View(),
                                   .serverProgram = "server",
                                   .botProgram = "bots",
                                   .filePrefix = prefix.View()};
        CHECK(RunNetSweepOnce(desc, system, result));
        CHECK(system.HasCleanedUp());
        CHECK((result.verdict == NetSweepVerdict::Measured) == result.why.IsEmpty());
        return result.verdict;
    }

    Script script;
    Scratch scratch;
    FakeSystem system;
    NetSweepPlan plan;
    NetSweepValues values{NetAllocator()};
    StringBuilder<> prefix{NetAllocator()};
    NetSweepRunResult result;
};

double Value(const NetSweepRunResult& result, Span<const NetSweepMetric> metrics,
             StringView name) noexcept {
    for (usize index = 0; index < metrics.Size() && index < result.numbers.Size(); ++index) {
        if (metrics[index].name == name) {
            return result.numbers[index];
        }
    }

    CHECK(false);
    return -1.0;
}

void Expect(const Script& script, NetSweepVerdict verdict, StringView why,
            StringView more = {}) noexcept {
    RunBed bed(script, more);
    CHECK(bed.Run() == verdict);
    CHECK(bed.result.why.View().Contains(why));
}

} // namespace

TEST(NetSweepRun_MeasuresAfterTheWarmUp) {
    RunBed bed({}, "affinity: {server: '0-1', bots: '2'}, levels: 'all', joinRate: 5");
    REQUIRE(bed.Run() == NetSweepVerdict::Measured);
    REQUIRE(bed.system.processes.Size() == 2);
    const FakeProcess& server = *bed.system.processes[0];
    const FakeProcess& bots = *bed.system.processes[1];
    CHECK(server.processors == 3 && bots.processors == 4);
    CHECK(!server.isKilled && !bots.isKilled);
    // 봇이 나간 뒤에 서버를 끝낸다.
    CHECK(bots.endedNs != Never && server.closedNs >= bots.endedNs);
    CHECK(bots.arguments[0].View() == StringView("127.0.0.1:9000"));
    CHECK(bots.Number("--count") == 10 && bots.Number("--join-rate") == 5);
    CHECK(bots.Argument("--instance") == StringView("000000000000abc1"));
    CHECK(bots.Argument("--level-set") == StringView("all"));
    CHECK(bots.Argument("--levels-file") == server.Argument("--set=net.levels.file="));
    CHECK(bots.Argument("--report").EndsWith("0-1-1-0.bots.json"));

    // 서버가 뜬 지 1초에 봇이 뜨고, 3초에 모두 붙고, 4초에 준비가 끝난다. 그때 3번까지 나왔고 4번은
    // 모으는 중이므로 5번부터 셋이다. tick의 값은 번호에 1을 더한 것과 2다.
    const Span<const NetSweepMetric> metrics = NetSweepSteadyMetrics();
    CHECK(Value(bed.result, metrics, "ticks") == 6.0);
    CHECK(Value(bed.result, metrics, "tick_max_ms") == 8.0);
    CHECK(Value(bed.result, metrics, "cpu_cores") == 0.5);
    CHECK(Value(bed.result, metrics, "sent_bps_per_connection") == 800.0);
    CHECK(Value(bed.result, metrics, "objects") == 1'000.0);
    CHECK(Value(bed.result, metrics, "other_cpu_cores") == bed.result.noise.otherCpuCores);
    CHECK(bed.result.noise.otherCpuCores > 0.09 && bed.result.noise.otherCpuCores < 0.11);
    // 준비하는 동안의 것은 들지 않는다.
    CHECK(bed.result.noise.turns >= 4'000 && bed.result.noise.turns <= 5'000);
    CHECK(bed.result.bots.turns >= 7'000 && bed.result.bots.longestLateMs == 7.5);
    CHECK(bed.result.build.View() == StringView("b1") && bed.result.workers == 4);
    CHECK(bed.result.configuration.View() == StringView("Debug"));
    CHECK(bed.result.bots.playing == 10 && !bed.result.load.IsOver());
    CHECK(bed.result.load.longestStage == 4);
    // 두 쪽의 출력을 남긴다.
    CHECK(bed.scratch.Read("0-1-1-0.log").View() == StringView("bye\n"));
    CHECK(bed.scratch.Read("0-1-1-0.bots.log").View().StartsWith("something else\n{"));
}

TEST(NetSweepRun_AddsUpSeveralServers) {
    RunBed bed({});
    bed.plan = {};
    MakePlan(bed.plan, "joinRate: 10");
    REQUIRE(TryMakeNetSweepValues(bed.plan, nullptr, 0, bed.values));
    for (usize index = 0; index < bed.plan.base.Size(); ++index) {
        bed.values[index] = bed.plan.base[index].name.View() == NetSweepServers ? StringView("2")
                                                                                : bed.values[index];
    }

    bed.system.serversPerRun = 2;
    REQUIRE(bed.Run() == NetSweepVerdict::Measured);
    REQUIRE(bed.system.processes.Size() == 4);
    CHECK(bed.system.processes[1]->Argument("--set=net.server.port=") == StringView("9001"));
    CHECK(bed.system.processes[3]->arguments[0].View() == StringView("127.0.0.1:9001"));
    CHECK(bed.system.processes[3]->Argument("--instance") == StringView("000000000000abc2"));
    CHECK(Value(bed.result, NetSweepSteadyMetrics(), "cpu_cores") == 1.0);
    CHECK(Value(bed.result, NetSweepSteadyMetrics(), "ticks") == 12.0);
    CHECK(bed.result.bots.playing == 20);
}

TEST(NetSweepRun_MeasuresTheJoins) {
    RunBed bed({.joinSeconds = 3}, "measure: 'join'");
    REQUIRE(bed.Run() == NetSweepVerdict::Measured);
    const Span<const NetSweepMetric> metrics = NetSweepJoinMetrics();
    CHECK(Value(bed.result, metrics, "join_seconds") == 3.0);
    // 봇을 띄울 때 모으던 1번부터, 모두 붙은 때 모으던 4번까지다.
    CHECK(Value(bed.result, metrics, "joins") == 4.0);
    CHECK(Value(bed.result, metrics, "tick_max_ms") == 5.0);
    // 가짜 서버는 언제나 같은 일을 하므로 접속의 몫이 없다.
    CHECK(Value(bed.result, metrics, "cpu_ms_per_join_least") == 0.0);
    CHECK(Value(bed.result, metrics, "cpu_ms_per_join_most") > 0.0);
    CHECK(Value(bed.result, metrics, "measured_seconds") == 4.0);
    CHECK(Value(bed.result, metrics, "other_cpu_cores") == bed.result.noise.otherCpuCores);

    // 봇이 붙기 앞의 묶음은 접속의 값에 들지 않는다.
    RunBed slow({.joinsFrom = 3, .joinSeconds = 5}, "measure: 'join'");
    REQUIRE(slow.Run() == NetSweepVerdict::Measured);
    CHECK(Value(slow.result, metrics, "joins") == 4.0);
    CHECK(Value(slow.result, metrics, "measured_seconds") == 4.0);

    // 뒤에 묶음이 많이 와서 그것들을 둔 자리가 옮겨져도 값이 같다. 어느 묶음에서 옮겨지든 그렇다.
    for (uint32 warmSeconds = 1; warmSeconds <= 40; ++warmSeconds) {
        RunBed longer({.joinSeconds = 3}, "measure: 'join'");
        longer.plan.warmSeconds = warmSeconds;
        REQUIRE(longer.Run() == NetSweepVerdict::Measured);
        REQUIRE(longer.result.numbers.Size() == bed.result.numbers.Size());
        for (const StringView name :
             {"join_seconds", "joins", "tick_max_ms", "cpu_ms_per_join_most", "sent_bytes_per_join",
              "objects", "workers"}) {
            CHECK(Value(longer.result, metrics, name) == Value(bed.result, metrics, name));
        }
    }
}

TEST(NetSweepRun_FailsWhenTheServerDoes) {
    Expect({.cannotStart = true}, NetSweepVerdict::Failed, "server 0 could not be started");
    Expect({.isComplete = false}, NetSweepVerdict::Failed, "did not finish its levels");
    Expect({.dies = 0}, NetSweepVerdict::Failed, "ended on its own with the exit code 3");
    Expect({.dies = 2}, NetSweepVerdict::Failed, "ended on its own with the exit code 3");
    Expect({.dies = 6}, NetSweepVerdict::Failed, "ended on its own with the exit code 3");
    Expect({.serverExit = 7}, NetSweepVerdict::Failed, "ended with the exit code 7");
    Expect({.skips = 6}, NetSweepVerdict::Failed, "lost a metrics window");
    Expect({.losesSample = true}, NetSweepVerdict::Failed, "the time of every tick");
    Expect({.mixesRuns = true}, NetSweepVerdict::Failed, "of another run");
    Expect({.silentAfter = 5}, NetSweepVerdict::Failed, "stopped writing its metrics");
    Expect({.silentAfter = 0}, NetSweepVerdict::Failed, "did not write its metrics");
    Expect({.garbage = "{}\n"}, NetSweepVerdict::Failed, "could not be read");

    RunBed stuck({.ignoresEnd = true});
    CHECK(stuck.Run() == NetSweepVerdict::Failed);
    CHECK(stuck.result.why.View().Contains("did not end in 30 seconds"));
    CHECK(stuck.system.processes[0]->isKilled);

    // 쉬지 않고 쓰는 서버도 다른 일을 막지 못한다.
    Expect({.floods = true}, NetSweepVerdict::Measured, "");
}

TEST(NetSweepRun_FailsWhenTheServerRunsWithOtherValues) {
    RunBed slow({.tickRate = 30});
    CHECK(slow.Run() == NetSweepVerdict::Failed);
    CHECK(slow.result.why.View().Contains("with tickRate 30 instead of 60"));
    // 봇을 띄우기 앞에 안다.
    CHECK(slow.system.processes.Size() == 1);
    Expect({.seatsMissing = 1}, NetSweepVerdict::Failed, "with connections 9 instead of 10");
    // 객체는 청한 것보다 많아도 된다.
    const struct {
        StringView name;
        StringView value;
        NetSweepVerdict verdict;
    } asked[] = {{"actors", "1001", NetSweepVerdict::Failed},
                 {"actors", "1000", NetSweepVerdict::Measured},
                 {"actors", "many", NetSweepVerdict::Failed},
                 {"workers", "3", NetSweepVerdict::Failed}};
    for (const auto& change : asked) {
        RunBed bed({});
        for (usize index = 0; index < bed.plan.base.Size(); ++index) {
            if (bed.plan.base[index].name.View() == change.name) {
                bed.values[index] = change.value;
            }
        }

        CHECK(bed.Run() == change.verdict);
        CHECK(bed.result.why.IsEmpty() || bed.result.why.View().Contains(change.name));
    }
}

TEST(NetSweepRun_TellsTheLimitOfTheServer) {
    Expect({.missing = 1}, NetSweepVerdict::Limit, "only 9 bots were playing in time");
    Expect({.reason = "timeout", .reasonAt = 1}, NetSweepVerdict::Limit,
           "connections closed: timeout 1");
    Expect({.closes = "reliable_overflow"}, NetSweepVerdict::Limit,
           "the server closed: reliable_overflow");
    Expect({.reason = "join_timeout", .reasonAt = 1, .botsEnd = 1, .botExit = 1},
           NetSweepVerdict::Limit, "join_timeout 1");

    // 끊긴 봇은 다시 붙지 않으므로 나머지가 들어올 때까지 기다리지 않는다.
    RunBed early({.joinSeconds = 50, .reason = "timeout", .reasonAt = 1});
    CHECK(early.Run() == NetSweepVerdict::Limit);
    CHECK(early.system.nowNs < 10 * SecondNs);

    // 재는 동안 끊겼으면 잰 값도 남긴다.
    RunBed late({.reason = "start_timeout", .reasonAt = 5});
    CHECK(late.Run() == NetSweepVerdict::Limit);
    CHECK(!late.result.numbers.IsEmpty());
    // 넘침은 여기서 판정하지 않는다.
    RunBed over({.overrun = 1});
    CHECK(over.Run() == NetSweepVerdict::Measured && over.result.load.IsOver());
}

TEST(NetSweepRun_NeedsEveryConnectionWhileItMeasures) {
    Expect({.loses = 6}, NetSweepVerdict::Failed, "only 9 connections while it was measured");
    Expect({.travels = 5}, NetSweepVerdict::Failed, "to another world");
    // 재기 앞에 돌아왔다.
    Expect({.travels = 1}, NetSweepVerdict::Measured, "");
    // 서버가 버티지 못한 것이 먼저다.
    Expect({.loses = 6, .reason = "timeout", .reasonAt = 5}, NetSweepVerdict::Limit, "timeout 1");
}

TEST(NetSweepRun_FailsWhenTheBotsAreTurnedAway) {
    Expect({.reason = "server_full", .reasonAt = 1}, NetSweepVerdict::Failed, "server_full 1");
    Expect({.reason = "content_mismatch", .reasonAt = 5}, NetSweepVerdict::Failed,
           "content_mismatch 1");
    Expect({.failure = "no answer", .botsEnd = 1, .botExit = 1}, NetSweepVerdict::Failed,
           "the bots gave up: no answer");
    Expect({.botsEnd = 1, .botExit = 2}, NetSweepVerdict::Failed, "did not take their arguments");
    Expect({.botsEnd = 5}, NetSweepVerdict::Failed, "ended before they were asked to");
    Expect({.botsEnd = 5, .botExit = 1}, NetSweepVerdict::Failed, "without a reason");

    RunBed stuck({.botsStay = true});
    CHECK(stuck.Run() == NetSweepVerdict::Failed);
    CHECK(stuck.result.why.View().Contains("the bots did not leave"));
    CHECK(stuck.system.processes[1]->isKilled && !stuck.system.processes[0]->isKilled);
}

TEST(NetSweepRun_TellsADisturbedRun) {
    Expect({.late = 1.5}, NetSweepVerdict::Tainted, "fell behind: 1.5%");
    Expect({.stalls = 5}, NetSweepVerdict::Tainted, "1 of them by more than 100 ms");
    // 재기가 끝난 뒤에 온 상태까지 본다.
    Expect({.stalls = 8}, NetSweepVerdict::Tainted, "1 of them by more than 100 ms");
    Expect({.late = 1.0}, NetSweepVerdict::Measured, "");
    Expect({.quietAfter = 5}, NetSweepVerdict::Tainted, "broke down");
    Expect({.errors = 1}, NetSweepVerdict::Tainted, "broke down");
    Expect({.botsEnd = 5, .botExit = 0xC000'0005}, NetSweepVerdict::Tainted, "broke down");
    Expect({.otherCores = 0.75}, NetSweepVerdict::Tainted, "other programs used 0.75 cores");
    Expect({.otherCores = 0.75}, NetSweepVerdict::Measured, "", "otherCpuCores: 1");

    // 읽을 수 없는 기계에서는 모른다고 적고 잰다.
    RunBed unknown({.otherCores = 9.0});
    unknown.system.knowsCpu = false;
    CHECK(unknown.Run() == NetSweepVerdict::Measured);
    CHECK(unknown.result.noise.otherCpuCores != unknown.result.noise.otherCpuCores);
}

TEST(NetSweepRun_TellsWhenItWasDisturbed) {
    // 잰 값은 들어오는 동안의 일에 더러워지지 않는다.
    Expect({.late = 50.0, .lateUntil = 1}, NetSweepVerdict::Measured, "");
    Expect({.stalls = 1}, NetSweepVerdict::Measured, "");
    Expect({.otherCores = 2.0, .otherUntil = 1}, NetSweepVerdict::Measured, "");
    // 접속을 잴 때는 그것이 잰 값이다.
    const StringView join = "measure: 'join'";
    Expect({.late = 50.0, .lateUntil = 1}, NetSweepVerdict::Tainted, "fell behind", join);
    Expect({.stalls = 1}, NetSweepVerdict::Tainted, "fell behind", join);
    Expect({.otherCores = 2.0, .otherUntil = 1}, NetSweepVerdict::Tainted, "other programs", join);

    // 봇이 들어오지 못한 것이 서버의 탓인지 알 수 없다.
    Expect({.missing = 1, .late = 50.0, .lateUntil = 4}, NetSweepVerdict::Tainted,
           "only 9 bots were playing in time; in the same run, the bots fell behind");
    Expect({.reason = "timeout", .reasonAt = 1, .otherCores = 2.0}, NetSweepVerdict::Tainted,
           "timeout 1; in the same run, other programs");
    Expect({.reason = "server_full", .reasonAt = 1, .otherCores = 2.0}, NetSweepVerdict::Failed,
           "server_full 1");
    RunBed unknown({.missing = 1, .otherCores = 9.0});
    unknown.system.knowsCpu = false;
    CHECK(unknown.Run() == NetSweepVerdict::Limit);
}

TEST(NetSweepNoise_KeepsTheWorst) {
    NetSweepNoise noise;
    noise.Merge({.turns = 10, .lateTurns = 2, .stalledTurns = 1, .otherCpuCores = 0.5});
    noise.Merge({.turns = 5, .lateTurns = 1});
    CHECK(noise.turns == 15 && noise.lateTurns == 3 && noise.stalledTurns == 1);
    CHECK(noise.otherCpuCores == 0.5);
    noise.Merge({.otherCpuCores = 0.25});
    CHECK(noise.otherCpuCores == 0.5);
    noise.Merge({.otherCpuCores = 0.75});
    CHECK(noise.otherCpuCores == 0.75);
}

TEST(NetSweepRun_StopsWhenAsked) {
    for (const uint64 second : {1, 3, 6}) {
        RunBed bed({});
        bed.system.stopsNs = bed.system.nowNs + second * SecondNs - SecondNs / 2;
        CHECK(bed.Run() == NetSweepVerdict::Stopped);
        CHECK(!bed.system.processes[0]->isKilled);
    }
}

TEST(NetSweepRun_JudgesInOrder) {
    NetSweepEvidence evidence;
    evidence.haveAllJoined = false;
    evidence.allowedCpuCores = 1.0;
    evidence.hasTraveled = true;
    evidence.hasLostConnections = true;
    const auto judge = [&](StringView why) noexcept {
        StringBuilder<> text(NetAllocator());
        const NetSweepVerdict verdict = JudgeNetSweepRun(evidence, text);
        CHECK(text.View().Contains(why));
        return verdict;
    };
    CHECK(judge("playing in time") == NetSweepVerdict::Limit);
    evidence.closes[static_cast<usize>(NetCloseReason::StartTimeout)] = 2;
    evidence.closes[static_cast<usize>(NetCloseReason::Kicked)] = 2;
    CHECK(judge("the server closed: start_timeout 2") == NetSweepVerdict::Limit);
    evidence.bots.reasons[static_cast<usize>(NetCloseReason::Timeout)] = 3;
    evidence.bots.reasons[static_cast<usize>(NetCloseReason::ReliableOverflow)] = 1;
    CHECK(judge("connections closed: timeout 3, reliable_overflow 1") == NetSweepVerdict::Limit);
    evidence.whole.otherCpuCores = 1.5;
    CHECK(judge("reliable_overflow 1; in the same run, other") == NetSweepVerdict::Tainted);
    evidence.measured = {.turns = 1'000, .lateTurns = 11, .otherCpuCores = 1.5};
    CHECK(judge("the bots fell behind: 1.1%") == NetSweepVerdict::Tainted);
    evidence.hasLostBots = true;
    CHECK(judge("broke down") == NetSweepVerdict::Tainted);
    evidence.bots.reasons[static_cast<usize>(NetCloseReason::Flood)] = 1;
    CHECK(judge("connections closed: flood 1") == NetSweepVerdict::Failed);
    evidence.failure = "the server is gone";
    CHECK(judge("the server is gone") == NetSweepVerdict::Failed);
    evidence.isStopped = true;
    CHECK(judge("stopped") == NetSweepVerdict::Stopped);
}

namespace {

// 측정 파일 하나를 끝까지 재는 시험이다.
struct SweepBed {
    SweepBed(Span<const Script> scripts, StringView more) noexcept {
        MakePlan(plan, more);
        system.files = &scratch.files;
        system.scripts = scripts;
    }

    Result<void> Run() noexcept {
        const NetSweepDesc desc{.plan = &plan,
                                .output = scratch.root.View(),
                                .commit = "abc",
                                .serverProgram = "server",
                                .botProgram = "bots"};
        auto swept = RunNetSweep(desc, system, record);
        CHECK(system.HasCleanedUp());
        return swept;
    }

    // 점마다 "번호 바꾼 값 판정"이다.
    bool Went(std::initializer_list<StringView> expected) noexcept {
        bool isSame = record.points.Size() == expected.size();
        usize index = 0;
        for (const StringView text : expected) {
            StringBuilder<> line(NetAllocator());
            if (index < record.points.Size()) {
                const NetSweepPoint& point = record.points[index];
                CHECK(line.TryAppendFormat("{} {}",
                                           point.axis != nullptr
                                               ? point.axis->values[point.index].View()
                                               : StringView("base"),
                                           NetSweepVerdictName(point.verdict)));
            }

            isSame = isSame && line.View() == text;
            ++index;
        }

        return isSame;
    }

    Scratch scratch;
    FakeSystem system;
    NetSweepPlan plan;
    NetSweepRecord record;
};

} // namespace

TEST(NetSweep_WalksTheAxesFromTheLightest) {
    const Script scripts[] = {{}};
    SweepBed bed(Span<const Script>(scripts),
                 "runs: 1, axes: {connections: [1, 20], workers: [4]}");
    REQUIRE(bed.Run());
    CHECK(bed.Went({"base measured", "1 measured", "20 measured"}));
    CHECK(bed.record.isFinished && bed.record.IsClean() && bed.record.skipped.IsEmpty());
    CHECK(bed.system.servers == 3);
    CHECK(bed.record.idleCpuCores > 0.24 && bed.record.idleCpuCores < 0.26);
    CHECK(bed.system.said.View().Contains("point 2: connections = 20"));

    JsonDocument document(NetAllocator());
    const String text = bed.scratch.Read("result.json");
    REQUIRE(document.Parse(text.View()).Succeeded());
    const JsonValue root = document.Root();
    CHECK(root.Find("setup").GetString() == StringView("local"));
    CHECK(root.Find("source").GetString() == StringView("scene"));
    CHECK(root.Find("finished").GetBool() && !root.Find("ended").IsValid());
    const JsonValue conditions = root.Find("conditions");
    CHECK(conditions.Find("commit").GetString() == StringView("abc"));
    CHECK(conditions.Find("build").GetString() == StringView("b1"));
    CHECK(conditions.Find("base").Find("connections").GetString() == StringView("10"));
    CHECK(conditions.Find("settings_at_base").Find("net.session.max_players").GetString() ==
          StringView("10"));
    REQUIRE(root.Find("points").Size() == 3);
    const JsonValue point = root.Find("points").At(2);
    CHECK(point.Find("changed").Find("connections").GetString() == StringView("20"));
    CHECK(point.Find("values").Find("cpu_cores").Find("median").TryGetDouble().Value() == 0.5);
    const JsonValue run = point.Find("runs").At(0);
    CHECK(run.Find("files").GetString() == StringView("points/2-1-1"));
    CHECK(run.Find("longest_stage").GetString() == StringView("send.judge"));
    CHECK(run.Find("values").Find("ticks").TryGetDouble().Value() == 6.0);
    CHECK(!bed.scratch.Read("points/2-1-1-0.jsonl").IsEmpty());

    const String table = bed.scratch.Read("result.md");
    CHECK(table.View().Contains("| 2 | connections = 20 | measured | 0.50 |"));
    CHECK(table.View().Contains("made-up scene"));
}

TEST(NetSweep_StopsAnAxisAtTheLimit) {
    // 기준 둘, 1 둘, 20은 첫 실행에서 한계다.
    const Script scripts[] = {{}, {}, {}, {}, {.reason = "timeout", .reasonAt = 5}, {}};
    SweepBed bed(Span<const Script>(scripts),
                 "runs: 2, axes: {connections: [1, 20, 40, 80], actors: [500, 250]}");
    REQUIRE(bed.Run());
    CHECK(bed.Went({"base measured", "1 measured", "20 limit", "250 measured"}));
    CHECK(bed.record.points[1].attempts.Size() == 2);
    CHECK(bed.record.points[2].attempts.Size() == 1 && bed.record.points[2].usedRuns == 1);
    REQUIRE(bed.record.skipped.Size() == 1);
    CHECK(bed.record.skipped[0].first == 3 && bed.record.IsClean());
    const String table = bed.scratch.Read("result.md");
    CHECK(table.View().Contains("connections = 40, 80"));
    JsonDocument document(NetAllocator());
    const String text = bed.scratch.Read("result.json");
    REQUIRE(document.Parse(text.View()).Succeeded());
    REQUIRE(document.Root().Find("not_measured").Size() == 2);
    CHECK(document.Root().Find("not_measured").At(1).Find("connections").GetString() ==
          StringView("80"));
}

TEST(NetSweep_StopsEveryAxisAtALimitedBase) {
    const Script scripts[] = {{.missing = 1}, {}};
    SweepBed bed(Span<const Script>(scripts),
                 "runs: 3, axes: {connections: [1, 20], tickRate: [60, 90]}");
    REQUIRE(bed.Run());
    // 기준보다 가벼운 것만 더 잰다.
    CHECK(bed.Went({"base limit", "1 measured"}));
    CHECK(bed.record.skipped.Size() == 2 && bed.record.IsClean());
    CHECK(bed.record.points[0].attempts.Size() == 1 && bed.record.points[0].usedRuns == 0);
}

TEST(NetSweep_MeasuresADisturbedRunOnceMore) {
    const Script tainted{.late = 50.0};
    const Script scripts[] = {{}, tainted, {}, tainted, tainted, tainted};
    SweepBed bed(Span<const Script>(scripts), "runs: 3, axes: {connections: [20]}");
    REQUIRE(bed.Run());
    // 기준: 잰 것, 방해받고 다시 잰 것, 두 번 모두 방해받은 것. 20은 모두 방해받았다.
    CHECK(bed.Went({"base measured", "20 tainted"}));
    CHECK(bed.record.points[0].attempts.Size() == 5 && bed.record.points[0].usedRuns == 2);
    CHECK(bed.record.points[1].attempts.Size() == 6 && bed.record.points[1].usedRuns == 0);
    CHECK(bed.record.points[1].why.View().Contains("fell behind"));
    CHECK(bed.record.isFinished && !bed.record.IsClean());
    CHECK(bed.scratch.Read("result.md").View().Contains("| 1 | connections = 20 | tainted | - |"));
    CHECK(!bed.scratch.Read("points/0-3-2-0.jsonl").IsEmpty());
}

TEST(NetSweep_CallsMostRunsOverTheBudgetTheLimit) {
    const Script over{.dropped = 1};
    const Script once[] = {{}, over, {}};
    SweepBed bed(Span<const Script>(once), "runs: 3");
    REQUIRE(bed.Run());
    CHECK(bed.Went({"base measured"}));
    CHECK(bed.record.points[0].why.View().Contains("1 of 3 runs went over the budget"));
    CHECK(bed.record.points[0].why.View().Contains("send.judge"));

    const Script twice[] = {over, {}, over};
    SweepBed more(Span<const Script>(twice), "runs: 3");
    REQUIRE(more.Run());
    CHECK(more.Went({"base limit"}) && more.record.points[0].usedRuns == 3);
    // 반은 넘지 않은 것이다.
    const Script half[] = {over, {}};
    SweepBed even(Span<const Script>(half), "runs: 2");
    REQUIRE(even.Run());
    CHECK(even.Went({"base measured"}));
}

TEST(NetSweep_GivesUpAfterThreeFailures) {
    const Script failed{.serverExit = 1};
    const Script scripts[] = {failed, failed, {}, {}, failed};
    SweepBed bed(Span<const Script>(scripts),
                 "runs: 2, axes: {connections: [1, 2, 3, 4, 5, 6, 7]}");
    REQUIRE(bed.Run());
    // 실패는 그 점의 남은 실행을 돌지 않게 하고, 되는 점이 하나 있으면 다시 센다.
    CHECK(bed.Went({"base failed", "1 failed", "2 measured", "3 failed", "4 failed", "5 failed"}));
    CHECK(!bed.record.isFinished && !bed.record.IsClean());
    CHECK(bed.record.ended.View().Contains("3 points in a row failed"));
    CHECK(bed.record.points[0].attempts.Size() == 1);
    CHECK(bed.record.points[0].usedRuns == 0);
    CHECK(bed.scratch.Read("result.md").View().Contains("Not finished: 3 points"));
}

TEST(NetSweep_GivesNoValuesForAFailedPoint) {
    const Script scripts[] = {{}, {.serverExit = 1}};
    SweepBed bed(Span<const Script>(scripts), "runs: 2");
    REQUIRE(bed.Run());
    CHECK(bed.Went({"base failed"}) && bed.record.points[0].usedRuns == 1);
    CHECK(bed.scratch.Read("result.md").View().Contains("| 0 | base | failed | - |"));
    JsonDocument document(NetAllocator());
    const String text = bed.scratch.Read("result.json");
    REQUIRE(document.Parse(text.View()).Succeeded());
    const JsonValue point = document.Root().Find("points").At(0);
    CHECK(!point.Find("values").IsValid());
    // 되었던 실행의 값은 그 실행에 있다.
    CHECK(point.Find("runs").At(0).Find("values").IsValid());
    CHECK(point.Find("runs").At(0).Find("bot_turns").TryGetUInt64().Value() != 0);
    CHECK(!point.Find("runs").At(1).Find("values").IsValid());
}

TEST(NetSweep_GoesOnWhenTheResultIsHeldByAnother) {
    const Script scripts[] = {{}};
    for (const bool isReleased : {true, false}) {
        SweepBed bed(Span<const Script>(scripts), "runs: 1, axes: {connections: [20]}");
        StringBuilder<> path(NetAllocator());
        REQUIRE(path.TryAppendFormat("{}/result.json", bed.scratch.root.View()));
        bed.system.blockedPath = path.View();
        // 놀 때 5초와 첫 점 9초 남짓을 막는다.
        bed.system.blockedUntilNs = isReleased ? bed.system.nowNs + 17 * SecondNs : Never;
        CHECK(bed.Run().IsOk() == isReleased);
        CHECK(bed.Went({"base measured", "20 measured"}));
        CHECK(bed.system.said.View().Contains("could not be written yet"));
        CHECK(!isReleased || !bed.scratch.Read("result.json").IsEmpty());
    }
}

TEST(NetSweep_EndsWhenTheServerIsRebuilt) {
    const Script scripts[] = {{}, {.build = "b2"}};
    SweepBed bed(Span<const Script>(scripts), "runs: 1, axes: {connections: [1, 2]}");
    REQUIRE(bed.Run());
    CHECK(bed.Went({"base measured", "1 failed"}) && !bed.record.IsClean());
    CHECK(bed.record.ended.View().Contains("another build"));
}

TEST(NetSweep_KeepsWhatItHasWhenStopped) {
    const Script scripts[] = {{}};
    SweepBed bed(Span<const Script>(scripts), "runs: 1, axes: {connections: [1, 2]}");
    bed.system.stopsNs = bed.system.nowNs + 20 * SecondNs;
    REQUIRE(bed.Run());
    CHECK(bed.Went({"base measured", "1 stopped"}) && !bed.record.IsClean());
    JsonDocument document(NetAllocator());
    const String text = bed.scratch.Read("result.json");
    REQUIRE(document.Parse(text.View()).Succeeded());
    CHECK(document.Root().Find("points").Size() == 2);
    CHECK(!document.Root().Find("finished").GetBool());
    CHECK(document.Root().Find("ended").GetString().Contains("stopped"));
}

TEST(NetSweep_NeedsAnEmptyFolder) {
    const Script scripts[] = {{}};
    SweepBed bed(Span<const Script>(scripts), "runs: 1");
    REQUIRE(bed.Run());
    const usize servers = bed.system.servers;
    NetSweepRecord again;
    const NetSweepDesc desc{.plan = &bed.plan,
                            .output = bed.scratch.root.View(),
                            .serverProgram = "server",
                            .botProgram = "bots"};
    auto refused = RunNetSweep(desc, bed.system, again);
    CHECK(!refused && refused.Error() == ErrorCode::AlreadyExists);
    CHECK(bed.system.servers == servers && again.points.IsEmpty());
}

TEST(NetSweep_SaysWhatItDoesNotKnow) {
    const Script scripts[] = {{}};
    SweepBed bed(Span<const Script>(scripts), "runs: 1, measure: 'join'");
    bed.system.knowsCpu = false;
    REQUIRE(bed.Run());
    JsonDocument document(NetAllocator());
    const String text = bed.scratch.Read("result.json");
    REQUIRE(document.Parse(text.View()).Succeeded());
    CHECK(document.Root().Find("conditions").Find("idle_cpu_cores").IsNull());
    const JsonValue values = document.Root().Find("points").At(0).Find("values");
    CHECK(values.Find("other_cpu_cores").Find("median").IsNull());
    CHECK(values.Find("cpu_ms_per_join_least").Find("calculated").GetBool());
    CHECK(!values.Find("join_seconds").Find("calculated").IsValid());
    CHECK(bed.scratch.Read("result.md").View().Contains("is unknown on this computer"));
}

} // namespace net_sweep_run_tests_file
} // namespace rocks::net::test
