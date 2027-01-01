#include <NetBotTool/NetSweepWindow.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <math.h>

namespace rocks::net {
namespace {

constexpr uint64 MetricsVersion = 1;
constexpr double BytesPerMiB = 1024.0 * 1024.0;
constexpr double BitsPerByte = 8.0;
constexpr double MsPerSecond = 1'000.0;
constexpr StringView CloseFault = "session.close.";

// 묶음 한 줄을 읽는다. 없는 칸을 만나면 IsGood이 거짓이 된다.
class Line {
public:
    explicit Line(JsonValue root) noexcept : root_(root), at_(root) {
    }

    // 이제부터 그 객체의 칸을 읽는다.
    void Enter(StringView name) noexcept {
        at_ = root_.Find(name);
        isGood_ = isGood_ && at_.IsObject();
    }

    void EnterInner(StringView name) noexcept {
        at_ = at_.IsObject() ? at_.Find(name) : JsonValue();
        isGood_ = isGood_ && at_.IsObject();
    }

    JsonValue Find(StringView name) const noexcept {
        return at_.IsObject() ? at_.Find(name) : JsonValue();
    }

    template <class Number>
    void Count(StringView name, Number& out) noexcept {
        auto read = Find(name).IsValid() ? Find(name).TryGetUInt64()
                                         : Result<uint64>::Failure(ErrorCode::NotFound);
        isGood_ = isGood_ && read && read.Value() <= NumericLimits<Number>::Max();
        out = isGood_ ? static_cast<Number>(read.Value()) : 0;
    }

    void Real(StringView name, double& out) noexcept {
        auto read = Find(name).IsValid() ? Find(name).TryGetDouble()
                                         : Result<double>::Failure(ErrorCode::NotFound);
        isGood_ = isGood_ && read && isfinite(read.Value()) && read.Value() >= 0.0;
        out = isGood_ ? read.Value() : 0.0;
    }

    Result<void> Text(StringView name, String& out) noexcept {
        const JsonValue value = Find(name);
        isGood_ = isGood_ && value.IsValid() && value.IsString();
        return isGood_ ? out.TryAssign(value.GetString()) : Result<void>::Success();
    }

    Result<void> Numbers(StringView name, Array<float>& out) noexcept {
        const JsonValue list = Find(name);
        isGood_ = isGood_ && list.IsValid() && list.IsArray();
        if (!isGood_) {
            return Result<void>::Success();
        }

        if (auto reserved = out.TryReserve(list.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < list.Size(); ++index) {
            auto read = list.At(index).TryGetDouble();
            isGood_ = isGood_ && read && isfinite(read.Value());
            // 자리는 미리 잡았다.
            (void)out.TryPushBack(isGood_ ? static_cast<float>(read.Value()) : 0.0F);
        }

        return Result<void>::Success();
    }

    void Require(bool condition) noexcept {
        isGood_ = isGood_ && condition;
    }

    bool IsGood() const noexcept {
        return isGood_;
    }

private:
    JsonValue root_;
    JsonValue at_;
    bool isGood_ = true;
};

void ReadCloses(JsonValue root, NetSweepWindow& out) noexcept {
    const JsonValue faults = root.Find("faults");
    if (!faults.IsValid() || !faults.IsObject()) {
        return;
    }

    for (usize index = 0; index < faults.Size(); ++index) {
        const StringView name = faults.KeyAt(index);
        auto count = faults.ValueAt(index).TryGetUInt64();
        if (!name.StartsWith(CloseFault) || !count) {
            continue;
        }

        const usize start = CloseFault.ByteCount();
        const StringView reason = name.SliceBytes(start, name.ByteCount() - start);
        for (uint8 code = 0; code < NetCloseReasonCount; ++code) {
            if (reason == StringView(NetCloseReasonName(static_cast<NetCloseReason>(code)))) {
                out.closes[code] = static_cast<uint32>(count.Value());
            }
        }
    }
}

// 연결이 있을 때만, 접속이 있었을 때만 있는 칸이다. 없으면 NaN이다.
double ReadInner(JsonValue root, StringView group, StringView name, StringView value) noexcept {
    JsonValue at = root.Find(group);
    at = at.IsValid() && at.IsObject() ? at.Find(name) : JsonValue();
    at = at.IsValid() && at.IsObject() ? at.Find(value) : JsonValue();
    auto read = at.IsValid() ? at.TryGetDouble() : Result<double>::Failure(ErrorCode::NotFound);
    return read ? read.Value() : platform::PlatformMath::QuietNaN<double>();
}

// 아는 값 가운데 큰 것이다.
double MaxKnown(double left, double right) noexcept {
    return isnan(left) || right > left ? right : left;
}

Result<void> ReadWindow(JsonValue root, NetSweepWindow& out) noexcept {
    if (!root.IsObject()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Line line(root);
    uint64 version = 0;
    line.Count("v", version);
    line.Require(version == MetricsVersion);
    String run(NetAllocator());
    if (auto read = line.Text("run", run); !read) {
        return read;
    }

    constexpr uint32 Hex = 16;
    auto parsed = TryParseUInt64(run.View(), Hex);
    line.Require(parsed.IsOk());
    out.run = parsed ? parsed.Value() : 0;
    line.Count("seq", out.sequence);
    line.Real("seconds", out.seconds);
    const JsonValue last = root.Find("final");
    out.isFinal = last.IsValid() && last.IsBool() && last.GetBool();
    line.Count("connections", out.connections);
    line.Count("objects", out.objects);

    line.Enter("server");
    if (auto read = line.Text("build", out.build); !read) {
        return read;
    }

    if (auto read = line.Text("configuration", out.configuration); !read) {
        return read;
    }

    line.Count("tick_rate", out.tickRate);
    line.Count("workers", out.workers);
    line.Count("max_players", out.maxPlayers);

    line.Enter("tick");
    line.Count("count", out.ticks);
    line.Count("overrun", out.overrunTicks);
    line.Count("dropped", out.droppedTicks);
    line.Enter("cpu");
    line.Real("process_s", out.processSeconds);
    line.Real("lane_s", out.laneSeconds);
    line.Real("network_s", out.networkSeconds);
    line.EnterInner("stage");
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        line.Real(NetStageNames[stage], out.stageSeconds[stage]);
    }

    line.Enter("memory");
    line.Count("net_bytes", out.netBytes);
    line.Count("process_bytes", out.processBytes);
    line.Enter("traffic");
    line.Count("sent_datagrams", out.sentDatagrams);
    line.Count("recv_datagrams", out.receivedDatagrams);
    line.Count("sent_wire_bytes", out.sentWireBytes);
    line.Count("recv_wire_bytes", out.receivedWireBytes);
    line.Enter("samples");
    if (auto read = line.Numbers("tick_ms", out.tickMs); !read) {
        return read;
    }

    if (auto read = line.Numbers("network_ms", out.networkMs); !read) {
        return read;
    }

    if (!line.IsGood()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.sentBpsP95 = ReadInner(root, "conn", "sent_bps", "p95");
    out.starvedMost = ReadInner(root, "conn", "starved", "max");
    out.syncMsP95 = ReadInner(root, "join", "sync_ms", "p95");
    if (const JsonValue join = root.Find("join"); join.IsValid() && join.IsObject()) {
        Line joined(join);
        joined.Count("accepted", out.joins);
    }

    ReadCloses(root, out);
    return Result<void>::Success();
}

enum class Steady : uint8 {
    CpuCores,
    NetworkCores,
    LaneCores,
    TickP50,
    TickP99,
    TickMax,
    NetworkP50,
    NetworkP99,
    NetworkMax,
    NetMiB,
    ProcessMiB,
    SentBps,
    ReceivedBps,
    SentPps,
    ReceivedPps,
    SentBpsP95,
    StarvedMost,
    Ticks,
    Overrun,
    Dropped,
    Objects,
    Workers,
    OtherCpuCores,
    Count
};

constexpr NetSweepMetric SteadyMetrics[] = {
    {"cpu_cores"},
    {"network_cores"},
    {"lane_cores"},
    {"tick_p50_ms"},
    {"tick_p99_ms"},
    {"tick_max_ms"},
    {"network_p50_ms"},
    {"network_p99_ms"},
    {"network_max_ms"},
    {"net_mib"},
    {"process_mib"},
    {"sent_bps_per_connection"},
    {"received_bps_per_connection"},
    {"sent_packets_per_connection"},
    {"received_packets_per_connection"},
    {"sent_bps_p95_worst_window"},
    {"starved_most"},
    {"ticks"},
    {"overrun_ticks"},
    {"dropped_ticks"},
    {"objects"},
    {"workers"},
    {"other_cpu_cores"},
};
static_assert(sizeof(SteadyMetrics) / sizeof(SteadyMetrics[0]) ==
              static_cast<usize>(Steady::Count));

enum class Join : uint8 {
    Seconds,
    MeasuredSeconds,
    Joins,
    TickP99,
    TickMax,
    SyncMsP95,
    Overrun,
    Dropped,
    CpuMsPerJoinLeast,
    CpuMsPerJoinMost,
    BytesPerJoin,
    Objects,
    Workers,
    OtherCpuCores,
    Count
};

constexpr NetSweepMetric JoinMetrics[] = {
    {"join_seconds"},
    {"measured_seconds"},
    {"joins"},
    {"tick_p99_ms"},
    {"tick_max_ms"},
    {"sync_p95_ms_worst_window"},
    {"overrun_ticks"},
    {"dropped_ticks"},
    {"cpu_ms_per_join_least", true},
    {"cpu_ms_per_join_most", true},
    {"sent_bytes_per_join", true},
    {"objects"},
    {"workers"},
    {"other_cpu_cores"},
};
static_assert(sizeof(JoinMetrics) / sizeof(JoinMetrics[0]) == static_cast<usize>(Join::Count));

// 묶음들의 합이다.
struct Totals {
    // 서버마다의 길이를 더한 것과 가장 긴 것이다.
    double serverSeconds = 0.0;
    double longestSeconds = 0.0;
    // 서버마다의 core를 더한 것이다.
    double processCores = 0.0;
    double networkCores = 0.0;
    double laneCores = 0.0;
    double processSeconds = 0.0;
    // 묶음의 길이와 그 끝의 연결 수를 곱한 것이다.
    double connectionSeconds = 0.0;
    double sentBytes = 0.0;
    double receivedBytes = 0.0;
    double sentDatagrams = 0.0;
    double receivedDatagrams = 0.0;
    // 서버마다 가장 많았을 때를 더한 것이다.
    double netBytes = 0.0;
    double processBytes = 0.0;
    double objects = 0.0;
    double sentBpsP95 = platform::PlatformMath::QuietNaN<double>();
    double starvedMost = platform::PlatformMath::QuietNaN<double>();
    double syncMsP95 = platform::PlatformMath::QuietNaN<double>();
    double joins = 0.0;
    double workers = 0.0;
};

Totals AddUp(NetSweepSpans servers) noexcept {
    Totals sum;
    for (const Span<const NetSweepWindow> windows : servers) {
        double seconds = 0.0;
        double process = 0.0;
        double network = 0.0;
        double lane = 0.0;
        uint64 netBytes = 0;
        uint64 processBytes = 0;
        uint64 objects = 0;
        for (const NetSweepWindow& window : windows) {
            seconds += window.seconds;
            process += window.processSeconds;
            network += window.networkSeconds;
            lane += window.laneSeconds;
            netBytes = math::Max(netBytes, window.netBytes);
            processBytes = math::Max(processBytes, window.processBytes);
            objects = math::Max(objects, window.objects);
            sum.connectionSeconds += window.seconds * window.connections;
            sum.sentBytes += static_cast<double>(window.sentWireBytes);
            sum.receivedBytes += static_cast<double>(window.receivedWireBytes);
            sum.sentDatagrams += static_cast<double>(window.sentDatagrams);
            sum.receivedDatagrams += static_cast<double>(window.receivedDatagrams);
            sum.sentBpsP95 = MaxKnown(sum.sentBpsP95, window.sentBpsP95);
            sum.starvedMost = MaxKnown(sum.starvedMost, window.starvedMost);
            sum.syncMsP95 = MaxKnown(sum.syncMsP95, window.syncMsP95);
            sum.joins += window.joins;
            sum.workers = math::Max(sum.workers, static_cast<double>(window.workers));
        }

        sum.serverSeconds += seconds;
        sum.longestSeconds = math::Max(sum.longestSeconds, seconds);
        sum.processSeconds += process;
        sum.netBytes += static_cast<double>(netBytes);
        sum.processBytes += static_cast<double>(processBytes);
        sum.objects += static_cast<double>(objects);
        if (seconds > 0.0) {
            sum.processCores += process / seconds;
            sum.networkCores += network / seconds;
            sum.laneCores += lane / seconds;
        }
    }

    return sum;
}

// 들어오는 동안의 연결과 시간의 곱이다. 묶음마다 처음과 끝의 수의 평균으로 본다. 첫 묶음 앞에는
// 연결이 없었다.
double JoiningConnectionSeconds(NetSweepSpans servers) noexcept {
    double sum = 0.0;
    for (const Span<const NetSweepWindow> windows : servers) {
        double before = 0.0;
        for (const NetSweepWindow& window : windows) {
            const double after = window.connections;
            sum += window.seconds * (before + after) / 2.0;
            before = after;
        }
    }

    return sum;
}

double PerUnit(double value, double units) noexcept {
    return units > 0.0 ? value / units : 0.0;
}

// 정렬한 값의 분위다. 실제로 있던 값 하나다(nearest rank). 지표의 분위와 같은 규칙이다.
double QuantileOf(Span<const float> sorted, double fraction) noexcept {
    if (sorted.IsEmpty()) {
        return 0.0;
    }

    const double rank = ceil(fraction * static_cast<double>(sorted.Size()));
    const usize index = rank > 1.0 ? static_cast<usize>(rank) - 1 : 0;
    return static_cast<double>(sorted[math::Min(index, sorted.Size() - 1)]);
}

// 모든 서버의 tick을 모아 정렬한다.
Result<void> Pool(NetSweepSpans servers, Array<float> NetSweepWindow::* samples,
                  Array<float>& out) noexcept {
    for (const Span<const NetSweepWindow> windows : servers) {
        for (const NetSweepWindow& window : windows) {
            if (auto added = out.TryAppend((window.*samples).View()); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    algo::Sort(out.View());
    return Result<void>::Success();
}

} // namespace

Result<usize> AppendNetSweepWindows(StringView text, Array<NetSweepWindow>& windows) noexcept {
    JsonDocument document(NetAllocator());
    usize start = 0;
    for (usize end = 0; end < text.ByteCount(); ++end) {
        if (text.Data()[end] != '\n') {
            continue;
        }

        const StringView line = text.SliceBytes(start, end - start);
        start = end + 1;
        if (line.IsEmpty()) {
            continue;
        }

        if (const JsonError error = document.Parse(line); !error.Succeeded()) {
            return Result<usize>::Failure(error.code == JsonErrorCode::OutOfMemory
                                              ? ErrorCode::OutOfMemory
                                              : ErrorCode::CorruptData);
        }

        NetSweepWindow window;
        if (auto read = ReadWindow(document.Root(), window); !read) {
            return Result<usize>::Failure(read.Error());
        }

        if (auto added = windows.TryPushBack(Move(window)); !added) {
            return Result<usize>::Failure(added.Error());
        }
    }

    return Result<usize>::Success(start);
}

NetSweepPick PickNetSweepWindows(Span<const NetSweepWindow> windows, const NetSweepRange& range,
                                 Span<const NetSweepWindow>& picked) noexcept {
    usize first = 0;
    while (first < windows.Size() && windows[first].sequence < range.first) {
        ++first;
    }

    double seconds = 0.0;
    for (usize index = first; index < windows.Size(); ++index) {
        const NetSweepWindow& window = windows[index];
        if (window.sequence != range.first + (index - first)) {
            return NetSweepPick::Missing;
        }

        if (window.tickMs.Size() != window.ticks || window.networkMs.Size() != window.ticks) {
            return NetSweepPick::Unsampled;
        }

        seconds += window.seconds;
        if (window.sequence >= range.last && seconds >= range.seconds) {
            picked = Span<const NetSweepWindow>(windows.Data() + first, index - first + 1);
            return NetSweepPick::Ready;
        }
    }

    return NetSweepPick::Waiting;
}

Span<const NetSweepWindow> TrimNetSweepJoin(Span<const NetSweepWindow> windows) noexcept {
    usize first = 0;
    while (first < windows.Size() && windows[first].connections == 0 && windows[first].joins == 0) {
        ++first;
    }

    usize end = windows.Size();
    while (end > first && windows[end - 1].joins == 0 && isnan(windows[end - 1].syncMsP95)) {
        --end;
    }

    return end == first ? windows : windows.Slice(first, end - first);
}

Span<const NetSweepMetric> NetSweepSteadyMetrics() noexcept {
    return Span<const NetSweepMetric>(SteadyMetrics);
}

Span<const NetSweepMetric> NetSweepJoinMetrics() noexcept {
    return Span<const NetSweepMetric>(JoinMetrics);
}

Result<void> MeasureNetSweepSteady(NetSweepSpans servers, double otherCpuCores,
                                   NetSweepNumbers& numbers) noexcept {
    numbers.Clear();
    if (auto sized = numbers.TryResize(static_cast<usize>(Steady::Count)); !sized) {
        return sized;
    }

    Array<float> ticks(NetAllocator());
    Array<float> network(NetAllocator());
    if (auto pooled = Pool(servers, &NetSweepWindow::tickMs, ticks); !pooled) {
        return pooled;
    }

    if (auto pooled = Pool(servers, &NetSweepWindow::networkMs, network); !pooled) {
        return pooled;
    }

    const Totals sum = AddUp(servers);
    const NetSweepLoad load = ReadNetSweepLoad(servers);
    const auto set = [&](Steady metric, double value) noexcept {
        numbers[static_cast<usize>(metric)] = value;
    };
    set(Steady::CpuCores, sum.processCores);
    set(Steady::NetworkCores, sum.networkCores);
    set(Steady::LaneCores, sum.laneCores);
    set(Steady::TickP50, QuantileOf(ticks.View(), 0.50));
    set(Steady::TickP99, QuantileOf(ticks.View(), 0.99));
    set(Steady::TickMax, QuantileOf(ticks.View(), 1.0));
    set(Steady::NetworkP50, QuantileOf(network.View(), 0.50));
    set(Steady::NetworkP99, QuantileOf(network.View(), 0.99));
    set(Steady::NetworkMax, QuantileOf(network.View(), 1.0));
    set(Steady::NetMiB, sum.netBytes / BytesPerMiB);
    set(Steady::ProcessMiB, sum.processBytes / BytesPerMiB);
    set(Steady::SentBps, PerUnit(sum.sentBytes * BitsPerByte, sum.connectionSeconds));
    set(Steady::ReceivedBps, PerUnit(sum.receivedBytes * BitsPerByte, sum.connectionSeconds));
    set(Steady::SentPps, PerUnit(sum.sentDatagrams, sum.connectionSeconds));
    set(Steady::ReceivedPps, PerUnit(sum.receivedDatagrams, sum.connectionSeconds));
    set(Steady::SentBpsP95, sum.sentBpsP95);
    set(Steady::StarvedMost, sum.starvedMost);
    set(Steady::Ticks, static_cast<double>(load.ticks));
    set(Steady::Overrun, static_cast<double>(load.overrunTicks));
    set(Steady::Dropped, static_cast<double>(load.droppedTicks));
    set(Steady::Objects, sum.objects);
    set(Steady::Workers, sum.workers);
    set(Steady::OtherCpuCores, otherCpuCores);
    return Result<void>::Success();
}

Result<void> MeasureNetSweepJoin(NetSweepSpans joining, NetSweepSpans after, double joinSeconds,
                                 double otherCpuCores, NetSweepNumbers& numbers) noexcept {
    numbers.Clear();
    if (auto sized = numbers.TryResize(static_cast<usize>(Join::Count)); !sized) {
        return sized;
    }

    Array<float> ticks(NetAllocator());
    if (auto pooled = Pool(joining, &NetSweepWindow::tickMs, ticks); !pooled) {
        return pooled;
    }

    const Totals during = AddUp(joining);
    const Totals rest = AddUp(after);
    const NetSweepLoad load = ReadNetSweepLoad(joining);
    // after의 것을 joining과 같은 길이로, 또는 연결과 시간의 곱이 같게 맞춘다.
    const double byTime = PerUnit(during.serverSeconds, rest.serverSeconds);
    const double byConnection = PerUnit(JoiningConnectionSeconds(joining), rest.connectionSeconds);
    const auto cpuMsPerJoin = [&](double scale) noexcept {
        const double seconds = during.processSeconds - rest.processSeconds * scale;
        return PerUnit(seconds * MsPerSecond, during.joins);
    };
    const auto set = [&](Join metric, double value) noexcept {
        numbers[static_cast<usize>(metric)] = value;
    };
    set(Join::Seconds, joinSeconds);
    set(Join::MeasuredSeconds, during.longestSeconds);
    set(Join::Joins, during.joins);
    set(Join::TickP99, QuantileOf(ticks.View(), 0.99));
    set(Join::TickMax, QuantileOf(ticks.View(), 1.0));
    set(Join::SyncMsP95, during.syncMsP95);
    set(Join::Overrun, static_cast<double>(load.overrunTicks));
    set(Join::Dropped, static_cast<double>(load.droppedTicks));
    set(Join::CpuMsPerJoinLeast, cpuMsPerJoin(byTime));
    set(Join::CpuMsPerJoinMost, cpuMsPerJoin(byConnection));
    set(Join::BytesPerJoin,
        PerUnit(during.sentBytes - rest.sentBytes * byConnection, during.joins));
    set(Join::Objects, during.objects);
    set(Join::Workers, during.workers);
    set(Join::OtherCpuCores, otherCpuCores);
    return Result<void>::Success();
}

NetSweepLoad ReadNetSweepLoad(NetSweepSpans servers) noexcept {
    NetSweepLoad load;
    double stages[NetStageCount] = {};
    for (const Span<const NetSweepWindow> windows : servers) {
        for (const NetSweepWindow& window : windows) {
            load.ticks += window.ticks;
            load.overrunTicks += window.overrunTicks;
            load.droppedTicks += window.droppedTicks;
            for (usize stage = 0; stage < NetStageCount; ++stage) {
                stages[stage] += window.stageSeconds[stage];
            }
        }
    }

    for (usize stage = 0; stage < NetStageCount; ++stage) {
        load.longestStage = stages[stage] > stages[load.longestStage] ? stage : load.longestStage;
    }

    return load;
}

double MedianOf(Span<double> values) noexcept {
    if (values.IsEmpty()) {
        return platform::PlatformMath::QuietNaN<double>();
    }

    for (const double value : values) {
        if (isnan(value)) {
            return value;
        }
    }

    algo::Sort(values);
    const usize middle = values.Size() / 2;
    return values.Size() % 2 != 0 ? values[middle] : (values[middle - 1] + values[middle]) / 2.0;
}

} // namespace rocks::net
