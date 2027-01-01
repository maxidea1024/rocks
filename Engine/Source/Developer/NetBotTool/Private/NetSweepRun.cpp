#include <NetBotTool/NetSweepRun.h>

#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <NetReplication/NetLevelRoster.h>
#include <math.h>

namespace rocks::net {
namespace {

constexpr uint64 SecondNs = 1'000'000'000;
constexpr uint32 PollMs = 20;
constexpr uint64 LevelsWaitNs = 60 * SecondNs;
constexpr uint64 JoinSlackNs = 60 * SecondNs;
// 묶음이 1초마다 나오므로 측정 시간보다 이만큼 늦으면 지표가 멈춘 것이다.
constexpr uint64 WindowSlackNs = 30 * SecondNs;
constexpr uint64 BotsLeaveNs = 10 * SecondNs;
constexpr uint64 ServerEndNs = 30 * SecondNs;
constexpr uint64 FilePollNs = SecondNs / 4;
constexpr uint64 MaxLevelsFileBytes = 256ull << 20;
// 줄바꿈 없이 이보다 길면 봇의 상태 줄이 아니다.
constexpr usize MaxLineBytes = 64u << 10;
constexpr uint32 UsageExit = 2;

constexpr double MostLatePercent = 1.0;
constexpr double MostLateMs = 100.0;

// 서버가 따라가지 못할 때의 사유다.
constexpr bool IsOverloadReason(NetCloseReason reason) noexcept {
    return reason == NetCloseReason::Timeout || reason == NetCloseReason::ReliableOverflow ||
           reason == NetCloseReason::JoinTimeout || reason == NetCloseReason::StartTimeout;
}

// 그만두게 한 사유들을 "timeout 3, server_full 1"처럼 적는다.
template <class Takes>
bool AppendReasons(const uint32 (&counts)[NetCloseReasonCount], StringView who,
                   StringBuilderBase& out, Takes takes) noexcept {
    bool hasAny = false;
    for (uint8 code = 0; code < NetCloseReasonCount; ++code) {
        const NetCloseReason reason = static_cast<NetCloseReason>(code);
        if (counts[code] != 0 && takes(reason)) {
            const StringView lead = hasAny ? StringView(", ") : who;
            (void)out.TryAppendFormat("{}{} {}", lead, StringView(NetCloseReasonName(reason)),
                                      counts[code]);
            hasAny = true;
        }
    }

    return hasAny;
}

// 기계와 자식들이 쓴 CPU를 한 번 읽은 것이다.
struct CpuMark {
    bool isKnown = false;
    uint64 atNs = 0;
    uint64 machineNs = 0;
    // 이 프로세스와 자식들이다.
    uint64 knownNs = 0;
};

double OtherCores(const CpuMark& from, const CpuMark& to) noexcept {
    if (!from.isKnown || !to.isKnown || to.atNs <= from.atNs) {
        return platform::PlatformMath::QuietNaN<double>();
    }

    const double machine = static_cast<double>(to.machineNs - from.machineNs);
    const double known = static_cast<double>(to.knownNs - from.knownNs);
    // 따로 읽은 값이라 빈 기계에서는 음수가 되기도 한다.
    return math::Max(0.0, machine - known) / static_cast<double>(to.atNs - from.atNs);
}

using Path = StringBuilder<>;

// 서버 하나와 거기에 붙는 봇들이다.
struct Lane {
    Path metrics{NetAllocator()};
    Path levels{NetAllocator()};
    Path report{NetAllocator()};
    platform::File serverLog;
    platform::File botLog;
    UniquePtr<NetSweepChild> server;
    UniquePtr<NetSweepChild> bots;
    uint16 port = 0;
    uint64 run = 0;
    bool hasServerEnded = false;
    bool haveBotsEnded = false;
    uint32 serverCode = 0;
    uint32 botCode = 0;

    // 지표 파일에서 읽은 곳과, 아직 줄이 되지 않은 글이다.
    uint64 metricsBytes = 0;
    Array<char> pending{NetAllocator()};
    Array<NetSweepWindow> windows{NetAllocator()};
    // 들어오는 동안과 그 뒤의 묶음이다.
    NetSweepRange joining;
    NetSweepRange steady;
    Span<const NetSweepWindow> joinPicked;
    Span<const NetSweepWindow> picked;

    Array<char> botLine{NetAllocator()};
    NetSweepBots status;
    double botSeconds = 0.0;
    String botFailure{NetAllocator()};
};

class Runner {
public:
    Runner(const NetSweepRunDesc& desc, NetSweepSystem& system, NetSweepRunResult& result) noexcept
        : desc_(desc), plan_(*desc.plan), system_(system), result_(result) {
    }

    Result<void> Run() noexcept;

private:
    template <class... Args>
    bool Fail(StringView format, const Args&... args) noexcept {
        if (failure_.IsEmpty()) {
            (void)failure_.TryAppendFormat(format, args...);
        }

        return false;
    }

    // 메모리가 모자라면 적고 실행을 그만둔다.
    bool Keep(const Result<void>& kept) noexcept {
        isOutOfMemory_ = isOutOfMemory_ || !kept;
        return kept || Fail("out of memory");
    }

    bool PrepareLanes() noexcept;
    bool OpenLog(platform::File& file, usize lane, StringView suffix) noexcept;
    bool StartServer(Lane& lane, usize index) noexcept;
    bool StartBots(Lane& lane, usize index) noexcept;
    bool WaitForLevels() noexcept;
    bool WaitForJoins() noexcept;
    bool Measure() noexcept;
    void KeepEvidence() noexcept;
    void Finish() noexcept;
    void EndBots(Lane& lane) noexcept;
    void Judge() noexcept;

    // 자식의 출력과 파일을 읽는다. 더 돌 수 없으면 거짓이다.
    bool Poll() noexcept;
    // 지금 몇 번 묶음까지 나왔는지 알아야 할 때다.
    bool ReadFilesNow() noexcept {
        filesReadNs_ = 0;
        return Poll();
    }

    void ReadServer(Lane& lane, usize index) noexcept;
    void ReadBots(Lane& lane) noexcept;
    void TakeBotLine(Lane& lane) noexcept;
    bool ReadMetrics(Lane& lane, usize index) noexcept;
    bool TakeWindows(Lane& lane, usize index) noexcept;
    bool CheckServer(const Lane& lane) noexcept;
    bool CheckValue(StringView name, uint64 actual, bool isLeast) noexcept;
    // range가 찰 때까지 기다린다.
    bool WaitForWindows(NetSweepRange Lane::* range, Span<const NetSweepWindow> Lane::* picked,
                        double seconds) noexcept;
    Result<void> KeepNumbers() noexcept;
    bool HaveBotsFailed() const noexcept;
    bool HaveBotsEnded() const noexcept;
    CpuMark MarkCpu() noexcept;

    // isDone이 참이 되거나, 더 돌 수 없거나, waitNs가 지날 때까지 Poll한다. 참이 되었는지를
    // 돌려준다.
    template <class Done>
    bool WaitUntil(uint64 waitNs, Done isDone) noexcept {
        const uint64 startNs = system_.NowNs();
        while (Poll()) {
            if (isDone()) {
                return true;
            }

            if (system_.NowNs() - startNs >= waitNs) {
                return false;
            }

            system_.Sleep(PollMs);
        }

        return false;
    }

    const NetSweepRunDesc& desc_;
    const NetSweepPlan& plan_;
    NetSweepSystem& system_;
    NetSweepRunResult& result_;
    // File은 옮길 수 없다.
    Array<UniquePtr<Lane>> lanes_{NetAllocator()};
    StringBuilder<> failure_{NetAllocator()};
    NetSweepEvidence evidence_;
    uint32 connections_ = 0;
    uint64 filesReadNs_ = 0;
    double joinSeconds_ = 0.0;
    double otherCpuCores_ = platform::PlatformMath::QuietNaN<double>();
    bool haveAllJoined_ = false;
    bool isClosingServers_ = false;
    bool isStopped_ = false;
    bool isOutOfMemory_ = false;
};

Result<void> Runner::Run() noexcept {
    connections_ = ReadNetSweepNumber(plan_, desc_.values, NetSweepConnections, 0);
    if (PrepareLanes() && WaitForLevels() && WaitForJoins()) {
        (void)Measure();
    }

    Finish();
    Judge();
    return isOutOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

bool Runner::OpenLog(platform::File& file, usize lane, StringView suffix) noexcept {
    Path path(NetAllocator());
    if (!Keep(path.TryAppendFormat("{}-{}{}", desc_.filePrefix, lane, suffix))) {
        return false;
    }

    const StringView text = path.View();
    const platform::FileStatus opened = file.Open(system_.Files(), text.Data(), text.ByteCount(),
                                                  platform::FileOpenMode::CreateAlways);
    return opened || Fail("{} could not be written", text);
}

bool Runner::PrepareLanes() noexcept {
    const uint32 servers = ReadNetSweepNumber(plan_, desc_.values, NetSweepServers, 1);
    for (usize index = 0; index < servers; ++index) {
        auto made = UniquePtr<Lane>::TryMake(NetAllocator());
        if (!made) {
            return Keep(Result<void>::Failure(made.Error()));
        }

        Lane& lane = *made.Value();
        lane.port = static_cast<uint16>(plan_.port + index);
        const StringView prefix = desc_.filePrefix;
        if (!Keep(lanes_.TryPushBack(Move(made.Value()))) ||
            !Keep(lane.metrics.TryAppendFormat("{}-{}.jsonl", prefix, index)) ||
            !Keep(lane.levels.TryAppendFormat("{}-{}.levels.json", prefix, index)) ||
            !Keep(lane.report.TryAppendFormat("{}-{}.bots.json", prefix, index)) ||
            !OpenLog(lane.serverLog, index, ".log") || !OpenLog(lane.botLog, index, ".bots.log") ||
            !StartServer(lane, index)) {
            return false;
        }
    }

    return true;
}

bool Runner::StartServer(Lane& lane, usize index) noexcept {
    Array<String> arguments(NetAllocator());
    const NetSweepServerFiles files{
        .port = lane.port, .metrics = lane.metrics.View(), .levels = lane.levels.View()};
    if (!Keep(AppendNetSweepServerArguments(plan_, desc_.values, files, arguments))) {
        return false;
    }

    auto started = system_.TryStart({.program = desc_.serverProgram,
                                     .arguments = arguments.View(),
                                     .processors = plan_.serverCores});
    if (!started) {
        return Fail("server {} could not be started: {}", index, ErrorCodeName(started.Error()));
    }

    lane.server = Move(started.Value());
    return true;
}

bool Runner::StartBots(Lane& lane, usize index) noexcept {
    Array<String> arguments(NetAllocator());
    const auto add = [&](StringView format, const auto&... args) noexcept {
        StringBuilder<> text(NetAllocator());
        String argument(NetAllocator());
        return Keep(text.TryAppendFormat(format, args...)) &&
               Keep(argument.TryAssign(text.View())) && Keep(arguments.TryPushBack(Move(argument)));
    };
    const StringView levels = plan_.levels == NetBotLevels::None  ? StringView("none")
                              : plan_.levels == NetBotLevels::All ? StringView("all")
                                                                  : StringView("persistent");
    if (!add("127.0.0.1:{}", lane.port) || !add("--count") || !add("{}", connections_) ||
        !add("--join-rate") ||
        !add("{}", ReadNetSweepNumber(plan_, desc_.values, NetSweepJoinRate, 1)) ||
        !add("--seed") || !add("{}", index + 1) || !add("--instance") ||
        !add("{:016x}", lane.run) || !add("--level-set") || !add("{}", levels) ||
        !add("--levels-file") || !add("{}", lane.levels.View()) || !add("--report") ||
        !add("{}", lane.report.View()) || !add("--exit-on-input-end")) {
        return false;
    }

    auto started = system_.TryStart(
        {.program = desc_.botProgram, .arguments = arguments.View(), .processors = plan_.botCores});
    if (!started) {
        return Fail("the bots could not be started: {}", ErrorCodeName(started.Error()));
    }

    lane.bots = Move(started.Value());
    return true;
}

bool Runner::WaitForLevels() noexcept {
    for (usize index = 0; index < lanes_.Size(); ++index) {
        Lane& lane = *lanes_[index];
        uint64 readNs = 0;
        const auto isReady = [&]() noexcept {
            const uint64 nowNs = system_.NowNs();
            if (readNs != 0 && nowNs - readNs < FilePollNs) {
                return false;
            }

            readNs = nowNs;
            Array<uint8> bytes(NetAllocator());
            bool existed = false;
            NetLevelRoster roster;
            auto read = ReadWholeFile(system_.Files(), lane.levels.View(), MaxLevelsFileBytes,
                                      bytes, existed);
            const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
            if (!read || !existed || !ReadNetLevelRoster(text, roster) || !roster.isComplete) {
                return false;
            }

            lane.run = roster.run;
            return true;
        };
        if (!WaitUntil(LevelsWaitNs, isReady)) {
            return Fail("server {} did not finish its levels in {} seconds", index,
                        LevelsWaitNs / SecondNs);
        }
    }

    return true;
}

bool Runner::HaveBotsFailed() const noexcept {
    for (const UniquePtr<Lane>& lane : lanes_) {
        bool hasFailed = lane->status.errors != 0;
        for (const uint32 count : lane->status.reasons) {
            hasFailed = hasFailed || count != 0;
        }

        if (hasFailed) {
            return true;
        }
    }

    return false;
}

bool Runner::HaveBotsEnded() const noexcept {
    for (const UniquePtr<Lane>& lane : lanes_) {
        if (lane->haveBotsEnded) {
            return true;
        }
    }

    return false;
}

bool Runner::WaitForJoins() noexcept {
    if (!ReadFilesNow()) {
        return false;
    }

    const CpuMark before = MarkCpu();
    for (usize index = 0; index < lanes_.Size(); ++index) {
        Lane& lane = *lanes_[index];
        // 지금 모으고 있는 묶음부터다.
        lane.joining.first = lane.windows.IsEmpty() ? 0 : lane.windows.Last().sequence + 1;
        if (!StartBots(lane, index)) {
            return false;
        }
    }

    const uint32 rate = ReadNetSweepNumber(plan_, desc_.values, NetSweepJoinRate, 1);
    const uint64 waitNs = uint64{connections_} * SecondNs / rate + JoinSlackNs;
    (void)WaitUntil(waitNs, [&]() noexcept {
        haveAllJoined_ = true;
        for (const UniquePtr<Lane>& lane : lanes_) {
            haveAllJoined_ = haveAllJoined_ && lane->status.playing == connections_;
            joinSeconds_ = math::Max(joinSeconds_, lane->botSeconds);
        }

        return haveAllJoined_ || HaveBotsFailed() || HaveBotsEnded();
    });
    if (!haveAllJoined_ || !failure_.IsEmpty() || isStopped_ || !ReadFilesNow()) {
        return false;
    }

    for (const UniquePtr<Lane>& lane : lanes_) {
        lane->joining.last = lane->windows.IsEmpty() ? 0 : lane->windows.Last().sequence + 1;
    }

    if (plan_.measuresJoin) {
        otherCpuCores_ = OtherCores(before, MarkCpu());
    }

    return true;
}

bool Runner::WaitForWindows(NetSweepRange Lane::* range, Span<const NetSweepWindow> Lane::* picked,
                            double seconds) noexcept {
    const auto areReady = [&]() noexcept {
        bool isReady = true;
        for (usize index = 0; index < lanes_.Size(); ++index) {
            Lane& lane = *lanes_[index];
            switch (PickNetSweepWindows(lane.windows.View(), lane.*range, lane.*picked)) {
            case NetSweepPick::Ready:
                break;
            case NetSweepPick::Waiting:
                isReady = false;
                break;
            case NetSweepPick::Missing:
                return Fail("server {} lost a metrics window after {}", index, (lane.*range).first);
            case NetSweepPick::Unsampled:
                return Fail("server {} did not keep the time of every tick", index);
            }
        }

        return isReady;
    };
    const uint64 waitNs = static_cast<uint64>(seconds * static_cast<double>(SecondNs));
    const bool areAllReady = WaitUntil(waitNs + WindowSlackNs, [&]() noexcept {
        return areReady() || !failure_.IsEmpty() || HaveBotsEnded();
    });
    if (!failure_.IsEmpty() || isStopped_ || HaveBotsEnded()) {
        return false;
    }

    return areAllReady || Fail("a server stopped writing its metrics");
}

bool Runner::Measure() noexcept {
    double seconds = plan_.measureSeconds;
    if (plan_.measuresJoin) {
        if (!WaitForWindows(&Lane::joining, &Lane::joinPicked, 0.0)) {
            return false;
        }

        seconds = 0.0;
        for (const UniquePtr<Lane>& lane : lanes_) {
            double joining = 0.0;
            for (const NetSweepWindow& window : lane->joinPicked) {
                joining += window.seconds;
            }

            seconds = math::Max(seconds, joining);
        }
    }

    const uint64 warmNs = uint64{plan_.warmSeconds} * SecondNs;
    const uint64 startNs = system_.NowNs();
    (void)WaitUntil(
        warmNs, [&]() noexcept { return system_.NowNs() - startNs >= warmNs || HaveBotsEnded(); });
    if (!failure_.IsEmpty() || isStopped_ || HaveBotsEnded()) {
        return false;
    }

    if (!ReadFilesNow()) {
        return false;
    }

    for (const UniquePtr<Lane>& lane : lanes_) {
        // 지금 모으고 있는 묶음에는 준비하는 동안의 것이 섞여 있다.
        lane->steady = {.first = lane->windows.IsEmpty() ? 1 : lane->windows.Last().sequence + 2,
                        .seconds = seconds};
    }

    const CpuMark before = MarkCpu();
    const bool isMeasured = WaitForWindows(&Lane::steady, &Lane::picked, seconds);
    if (!plan_.measuresJoin) {
        otherCpuCores_ = OtherCores(before, MarkCpu());
    }

    if (!isMeasured) {
        return false;
    }

    for (const UniquePtr<Lane>& lane : lanes_) {
        if (!CheckServer(*lane)) {
            return false;
        }
    }

    return Keep(KeepNumbers());
}

Result<void> Runner::KeepNumbers() noexcept {
    Array<Span<const NetSweepWindow>> joining(NetAllocator());
    Array<Span<const NetSweepWindow>> steady(NetAllocator());
    for (const UniquePtr<Lane>& lane : lanes_) {
        if (auto added = joining.TryPushBack(lane->joinPicked); !added) {
            return added;
        }

        if (auto added = steady.TryPushBack(lane->picked); !added) {
            return added;
        }
    }

    result_.load = ReadNetSweepLoad(plan_.measuresJoin ? joining.View() : steady.View());
    return plan_.measuresJoin
               ? MeasureNetSweepJoin(joining.View(), steady.View(), joinSeconds_, otherCpuCores_,
                                     result_.numbers)
               : MeasureNetSweepSteady(steady.View(), otherCpuCores_, result_.numbers);
}

bool Runner::CheckValue(StringView name, uint64 actual, bool isLeast) noexcept {
    const StringView text = FindNetSweepValue(plan_, desc_.values, name);
    auto asked = TryParseDouble(text);
    if (text.IsEmpty() || !asked) {
        return true;
    }

    const double value = static_cast<double>(actual);
    return value == asked.Value() || (isLeast && value > asked.Value()) ||
           Fail("the server runs with {} {} instead of {}", name, actual, text);
}

bool Runner::CheckServer(const Lane& lane) noexcept {
    for (const NetSweepWindow& window : lane.picked) {
        if (!CheckValue("tickRate", window.tickRate, false) ||
            !CheckValue(NetSweepConnections, window.maxPlayers, false) ||
            !CheckValue("actors", window.objects, true) ||
            !CheckValue("workers", window.workers, false)) {
            return false;
        }
    }

    return true;
}

CpuMark Runner::MarkCpu() noexcept {
    CpuMark mark;
    mark.atNs = system_.NowNs();
    mark.isKnown = system_.TryCpuTimes(mark.machineNs, mark.knownNs);
    for (const UniquePtr<Lane>& lane : lanes_) {
        for (NetSweepChild* child : {lane->server.Get(), lane->bots.Get()}) {
            uint64 childNs = 0;
            mark.isKnown = mark.isKnown && (child == nullptr || child->TryCpuTime(childNs));
            mark.knownNs += childNs;
        }
    }

    return mark;
}

bool Runner::Poll() noexcept {
    isStopped_ = isStopped_ || system_.IsStopRequested();
    const uint64 nowNs = system_.NowNs();
    const bool readsFiles = filesReadNs_ == 0 || nowNs - filesReadNs_ >= FilePollNs;
    filesReadNs_ = readsFiles ? nowNs : filesReadNs_;
    for (usize index = 0; index < lanes_.Size(); ++index) {
        Lane& lane = *lanes_[index];
        ReadServer(lane, index);
        ReadBots(lane);
        if (readsFiles) {
            (void)ReadMetrics(lane, index);
        }
    }

    return failure_.IsEmpty() && !isStopped_;
}

void Runner::ReadServer(Lane& lane, usize index) noexcept {
    if (!lane.server) {
        return;
    }

    // 끝난 것을 먼저 본다. 그래야 마지막에 쓴 글까지 읽는다.
    const bool hadEnded = lane.hasServerEnded;
    lane.hasServerEnded = hadEnded || lane.server->HasExited(lane.serverCode);
    char text[4'096];
    while (const usize bytes = lane.server->Read(Span<char>(text))) {
        (void)lane.serverLog.WriteAll(text, bytes);
    }

    if (lane.hasServerEnded && !hadEnded && !isClosingServers_) {
        (void)Fail("server {} ended on its own with the exit code {}", index, lane.serverCode);
    }
}

void Runner::ReadBots(Lane& lane) noexcept {
    if (!lane.bots) {
        return;
    }

    lane.haveBotsEnded = lane.haveBotsEnded || lane.bots->HasExited(lane.botCode);
    char text[4'096];
    while (const usize bytes = lane.bots->Read(Span<char>(text))) {
        (void)lane.botLog.WriteAll(text, bytes);
        for (usize index = 0; index < bytes; ++index) {
            if (text[index] == '\n') {
                TakeBotLine(lane);
                lane.botLine.Clear();
            } else if (lane.botLine.Size() < MaxLineBytes) {
                (void)Keep(lane.botLine.TryPushBack(text[index]));
            }
        }
    }
}

// 상태 줄이 아니면(표준 오류의 글) 지나간다.
void Runner::TakeBotLine(Lane& lane) noexcept {
    const StringView line(lane.botLine.Data(), lane.botLine.Size());
    JsonDocument document(NetAllocator());
    if (!line.StartsWith("{") || !document.Parse(line).Succeeded()) {
        return;
    }

    const JsonValue root = document.Root();
    const auto count = [&](JsonValue from, StringView name) noexcept {
        const JsonValue value = from.Find(name);
        auto read = value.IsValid() ? value.TryGetUInt64() : Result<uint64>::Success(0);
        return read ? static_cast<uint32>(read.Value()) : 0u;
    };
    const auto real = [&](StringView name) noexcept {
        const JsonValue value = root.Find(name);
        auto read = value.IsValid() ? value.TryGetDouble() : Result<double>::Success(0.0);
        return read ? read.Value() : 0.0;
    };
    NetSweepBots status;
    status.playing = count(root, "playing");
    status.errors = count(root, "errors");
    status.latePercent = real("late_pct");
    status.longestLateMs = real("longest_late_ms");
    const JsonValue reasons = root.Find("reasons");
    for (uint8 code = 0; reasons.IsValid() && reasons.IsObject() && code < NetCloseReasonCount;
         ++code) {
        status.reasons[code] =
            count(reasons, StringView(NetCloseReasonName(static_cast<NetCloseReason>(code))));
    }

    lane.status = status;
    lane.botSeconds = real("time_s");
    const JsonValue failure = root.Find("failure");
    if (failure.IsValid() && failure.IsString()) {
        (void)Keep(lane.botFailure.TryAssign(failure.GetString()));
    }
}

// 지난번에 읽은 곳 뒤의 글만 읽는다.
bool Runner::ReadMetrics(Lane& lane, usize index) noexcept {
    platform::File file;
    const StringView path = lane.metrics.View();
    if (!file.Open(system_.Files(), path.Data(), path.ByteCount(),
                   platform::FileOpenMode::ReadExisting)) {
        return true; // 아직 쓰지 않았다
    }

    uint64 size = 0;
    uint64 position = 0;
    bool isRead =
        file.Size(size) && size > lane.metricsBytes &&
        file.Seek(static_cast<int64>(lane.metricsBytes), platform::FileSeekOrigin::Begin, position);
    if (isRead) {
        const usize kept = lane.pending.Size();
        auto room =
            lane.pending.TryAppendUninitialized(static_cast<usize>(size - lane.metricsBytes));
        if (!room) {
            (void)file.Close();
            return Keep(Result<void>::Failure(room.Error()));
        }

        const platform::FileTransfer read =
            file.ReadExact(room.Value().Data(), room.Value().Size());
        // 줄이기만 하므로 실패하지 않는다.
        (void)lane.pending.TryResize(kept + read.bytes);
        lane.metricsBytes += read.bytes;
    }

    (void)file.Close();
    return !isRead || TakeWindows(lane, index);
}

bool Runner::TakeWindows(Lane& lane, usize index) noexcept {
    const usize known = lane.windows.Size();
    auto read =
        AppendNetSweepWindows(StringView(lane.pending.Data(), lane.pending.Size()), lane.windows);
    if (!read) {
        return read.Error() == ErrorCode::OutOfMemory
                   ? Keep(Result<void>::Failure(read.Error()))
                   : Fail("the metrics of server {} could not be read", index);
    }

    if (read.Value() != 0) {
        (void)lane.pending.TryRemoveAt(0, read.Value());
    }

    for (usize window = known; window < lane.windows.Size(); ++window) {
        const NetSweepWindow& taken = lane.windows[window];
        if (lane.run != 0 && taken.run != lane.run) {
            return Fail("the metrics of server {} are of another run", index);
        }

        result_.workers = math::Max(result_.workers, taken.workers);
        if (result_.configuration.IsEmpty() &&
            (!Keep(result_.build.TryAssign(taken.build.View())) ||
             !Keep(result_.configuration.TryAssign(taken.configuration.View())))) {
            return false;
        }
    }

    return true;
}

// 나가기 앞의 상태로 판정한다. 나가는 동안 닫힌 것은 서버의 탓이 아니다.
void Runner::KeepEvidence() noexcept {
    NetSweepBots& bots = evidence_.bots;
    for (const UniquePtr<Lane>& lane : lanes_) {
        bots.playing += lane->status.playing;
        bots.errors += lane->status.errors;
        bots.latePercent = math::Max(bots.latePercent, lane->status.latePercent);
        bots.longestLateMs = math::Max(bots.longestLateMs, lane->status.longestLateMs);
        for (usize code = 0; code < NetCloseReasonCount; ++code) {
            bots.reasons[code] += lane->status.reasons[code];
            for (const NetSweepWindow& window : lane->windows) {
                evidence_.closes[code] += window.closes[code];
            }
        }

        if (lane->haveBotsEnded && lane->botCode == 0) {
            (void)Fail("the bots ended before they were asked to");
        }
    }
}

// 그만두게 된 뒤에도 모두 정상으로 끝내 본다.
void Runner::Finish() noexcept {
    const auto wait = [&](uint64 waitNs, auto isDone) noexcept {
        const uint64 startNs = system_.NowNs();
        (void)Poll();
        while (!isDone() && system_.NowNs() - startNs < waitNs) {
            system_.Sleep(PollMs);
            (void)Poll();
        }
    };
    (void)Poll();
    KeepEvidence();
    for (const UniquePtr<Lane>& lane : lanes_) {
        if (lane->bots) {
            lane->bots->CloseInput();
        }
    }

    wait(BotsLeaveNs, [&]() noexcept {
        bool haveEnded = true;
        for (const UniquePtr<Lane>& lane : lanes_) {
            haveEnded = haveEnded && (!lane->bots || lane->haveBotsEnded);
        }

        return haveEnded;
    });
    isClosingServers_ = true;
    for (const UniquePtr<Lane>& lane : lanes_) {
        if (lane->bots) {
            EndBots(*lane);
        }

        if (lane->server) {
            lane->server->CloseInput();
        }
    }

    wait(ServerEndNs, [&]() noexcept {
        bool haveEnded = true;
        for (const UniquePtr<Lane>& lane : lanes_) {
            haveEnded = haveEnded && (!lane->server || lane->hasServerEnded);
        }

        return haveEnded;
    });
    for (usize index = 0; index < lanes_.Size(); ++index) {
        Lane& lane = *lanes_[index];
        if (lane.server && !lane.hasServerEnded) {
            lane.server->Kill();
            (void)Fail("server {} did not end in {} seconds", index, ServerEndNs / SecondNs);
        } else if (lane.server && lane.serverCode != 0) {
            (void)Fail("server {} ended with the exit code {}", index, lane.serverCode);
        }

        (void)lane.serverLog.Close();
        (void)lane.botLog.Close();
    }
}

// 종료 코드 1은 붙지 못했거나 끊긴 봇이 있다는 뜻이다. 상태 줄에 그 까닭이 있다.
void Runner::EndBots(Lane& lane) noexcept {
    bool isExplained = lane.status.errors != 0;
    for (const uint32 count : lane.status.reasons) {
        isExplained = isExplained || count != 0;
    }

    if (!lane.haveBotsEnded) {
        lane.bots->Kill();
        (void)Fail("the bots did not leave in {} seconds", BotsLeaveNs / SecondNs);
    } else if (!lane.botFailure.IsEmpty()) {
        (void)Fail("the bots gave up: {}", lane.botFailure.View());
    } else if (lane.botCode == UsageExit) {
        (void)Fail("the bots did not take their arguments");
    } else if (lane.botCode > UsageExit) {
        evidence_.hasLostBots = true;
    } else if (lane.botCode != 0 && !isExplained) {
        (void)Fail("the bots failed without a reason in their status");
    }
}

void Runner::Judge() noexcept {
    evidence_.failure = failure_.View();
    evidence_.isStopped = isStopped_;
    evidence_.haveAllJoined = haveAllJoined_;
    evidence_.otherCpuCores = otherCpuCores_;
    evidence_.allowedCpuCores = plan_.otherCpuCores;
    result_.bots = evidence_.bots;
    result_.otherCpuCores = otherCpuCores_;
    StringBuilder<> why(NetAllocator());
    result_.verdict = JudgeNetSweepRun(evidence_, why);
    (void)Keep(result_.why.TryAssign(why.View()));
}

} // namespace

StringView NetSweepVerdictName(NetSweepVerdict verdict) noexcept {
    switch (verdict) {
    case NetSweepVerdict::Measured:
        return "measured";
    case NetSweepVerdict::Limit:
        return "limit";
    case NetSweepVerdict::Tainted:
        return "tainted";
    case NetSweepVerdict::Failed:
        return "failed";
    case NetSweepVerdict::Stopped:
        return "stopped";
    }

    return "unknown";
}

NetSweepVerdict JudgeNetSweepRun(const NetSweepEvidence& evidence,
                                 StringBuilderBase& why) noexcept {
    if (evidence.isStopped) {
        (void)why.TryAppend("stopped by the user");
        return NetSweepVerdict::Stopped;
    }

    if (!evidence.failure.IsEmpty()) {
        (void)why.TryAppend(evidence.failure);
        return NetSweepVerdict::Failed;
    }

    const NetSweepBots& bots = evidence.bots;
    if (AppendReasons(bots.reasons, "connections closed: ", why,
                      [](NetCloseReason reason) { return !IsOverloadReason(reason); })) {
        return NetSweepVerdict::Failed;
    }

    if (evidence.hasLostBots || bots.errors != 0) {
        (void)why.TryAppend("the bots broke down");
        return NetSweepVerdict::Tainted;
    }

    if (bots.latePercent > MostLatePercent || bots.longestLateMs > MostLateMs) {
        (void)why.TryAppendFormat("the bots fell behind: {:.1f}% of their turns, {:.0f} ms at most",
                                  bots.latePercent, bots.longestLateMs);
        return NetSweepVerdict::Tainted;
    }

    // NaN은 견줄 수 없으므로 거짓이다.
    if (evidence.otherCpuCores > evidence.allowedCpuCores) {
        (void)why.TryAppendFormat("other programs used {:.2f} cores", evidence.otherCpuCores);
        return NetSweepVerdict::Tainted;
    }

    if (AppendReasons(bots.reasons, "connections closed: ", why, &IsOverloadReason) ||
        AppendReasons(evidence.closes, "the server closed: ", why, &IsOverloadReason)) {
        return NetSweepVerdict::Limit;
    }

    if (!evidence.haveAllJoined) {
        (void)why.TryAppendFormat("only {} bots were playing in time", bots.playing);
        return NetSweepVerdict::Limit;
    }

    return NetSweepVerdict::Measured;
}

Result<void> RunNetSweepOnce(const NetSweepRunDesc& desc, NetSweepSystem& system,
                             NetSweepRunResult& result) noexcept {
    Runner runner(desc, system, result);
    return runner.Run();
}

double MeasureIdleCpuCores(NetSweepSystem& system, uint32 seconds) noexcept {
    const auto mark = [&]() noexcept {
        CpuMark read;
        read.atNs = system.NowNs();
        read.isKnown = system.TryCpuTimes(read.machineNs, read.knownNs);
        return read;
    };
    const CpuMark before = mark();
    while (system.NowNs() - before.atNs < uint64{seconds} * SecondNs && !system.IsStopRequested()) {
        system.Sleep(PollMs);
    }

    return OtherCores(before, mark());
}

} // namespace rocks::net
