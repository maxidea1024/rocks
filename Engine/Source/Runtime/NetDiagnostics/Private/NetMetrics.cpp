#include <NetDiagnostics/NetMetrics.h>

#include "NetDiagnosticsLog.h"
#include "NetMetricsBatch.h"
#include "NetMetricsText.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatPublisher.h>
#include <NetBase/NetTime.h>
#include <NetSocket/NetMachineName.h>
#include <NetTransport/NetEndpoint.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <Platform/Path.h>
#include <Platform/ProcessMemory.h>
#include <math.h>

namespace rocks::net {
namespace {

constexpr double MsPerNs = 1e-6;
// 연결의 값을 읽는 간격이고, 연결마다의 양에 들기 위해 있어야 하는 시간이다.
constexpr uint64 SampleIntervalNs = 1'000'000'000;
// 서버가 밀리면 tick이 모자라지 넘치지는 않는다. 간격을 넘겨 만든 묶음을 위한 여유다.
constexpr double TickRoom = 1.25;

// 경보로 삼는 값이다(10.14절). 이것이 앞에 온다. 줄이 넘치면 뒤의 것부터 빠진다.
constexpr StringView AlarmNames[] = {"net.socket.recv_overflow",
                                     "net.socket.recv_queue_full",
                                     "net.socket.recv_truncated",
                                     "net.socket.send_dropped",
                                     "net.socket.send_blocked",
                                     "net.socket.send_failed",
                                     "net.conn.recv_queue_full",
                                     "net.conn.recv_limit_dropped",
                                     "net.conn.recv_retried",
                                     "net.conn.open_failed",
                                     "net.conn.violations",
                                     "net.crypto.open_failed",
                                     "net.crypto.replay_rejected",
                                     "net.packet.record_pool_full",
                                     "net.repl.oversize",
                                     "net.repl.tokens_full",
                                     "net.repl.placed_names_full",
                                     "net.repl.missed_dirty",
                                     "net.repl.checksum_mismatch",
                                     "net.session.initial_sync.timeouts",
                                     "net.session.join.pending_timeout",
                                     "net.path.probe_failed",
                                     "net.query.limited"};

// 이 이름으로 시작하는 counter는 모두 든다. 사유마다 하나씩이다.
constexpr StringView FaultFamilies[] = {"net.session.close.", "net.session.join.rejected.",
                                        "net.handshake.dropped."};

// 구간마다의 값을 얻는 counter다.
enum class Counted : uint8 {
    Overrun,
    Dropped,
    LaneNs,
    SentDatagrams,
    RecvDatagrams,
    SentBytes,
    RecvBytes,
    SentWireBytes,
    RecvWireBytes,
    RpcsReceived,
    Joins,
    Count
};

constexpr usize CountedCount = static_cast<usize>(Counted::Count);

constexpr StringView CountedNames[CountedCount] = {
    "net.tick.overrun",          "net.tick.dropped",           "net.socket.lane_busy_ns",
    "net.socket.sent_datagrams", "net.socket.recv_datagrams",  "net.socket.sent_bytes",
    "net.socket.recv_bytes",     "net.socket.sent_wire_bytes", "net.socket.recv_wire_bytes",
    "net.rpc.received",          "net.session.join.accepted"};

constexpr StringView JoinStatNames[NetMetricsJoinValueCount] = {
    "net.handshake.time_ms", "net.session.initial_sync.sync_ms",
    "net.session.initial_sync.levels_ms", "net.session.initial_sync.bytes",
    "net.session.initial_sync.objects"};

const NetStat* FindStat(StringView name, NetStatKind kind) noexcept {
    const NetStat* const stat = NetStatRegistry::Find(name);
    return stat != nullptr && stat->Kind() == kind ? stat : nullptr;
}

// 배포 서버는 단계 0만 센다. 그 위의 것을 실으면 세지 않은 것이 "없었다"로 읽힌다.
const NetStat* FindFault(StringView name) noexcept {
    const NetStat* const stat = FindStat(name, NetStatKind::Counter);
    ROCKS_ASSERT(stat == nullptr || stat->Tier() == NetStatAlways);
    return stat;
}

Result<void> CollectFaults(Array<const NetStat*>& faults) noexcept {
    for (const StringView name : AlarmNames) {
        if (const NetStat* const stat = FindFault(name)) {
            if (auto added = faults.TryPushBack(stat); !added) {
                return added;
            }
        }
    }

    for (const StringView family : FaultFamilies) {
        for (uint32 index = 0; index < NetStatRegistry::Count(); ++index) {
            const NetStat& stat = NetStatRegistry::At(index);
            if (stat.Kind() == NetStatKind::Counter && StringView(stat.Name()).StartsWith(family)) {
                ROCKS_ASSERT(stat.Tier() == NetStatAlways);
                if (auto added = faults.TryPushBack(&stat); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

uint32 IntervalWithin(uint32 intervalMs, bool keepsSamples) noexcept {
    const uint32 most = keepsSamples ? NetMetricsMaxSampledIntervalMs : NetMetricsMaxIntervalMs;
    return intervalMs == 0 ? 0 : math::Clamp(intervalMs, NetMetricsMinIntervalMs, most);
}

// 연결 하나가 지금까지 보내고 받은 것이다.
struct Traffic {
    uint32 connection = 0;
    uint64 startNs = 0;
    uint64 sentBytes = 0;
    uint64 recvBytes = 0;
    uint64 sentPackets = 0;
    uint64 recvPackets = 0;
};

const Traffic* FindTraffic(Span<const Traffic> sorted, uint32 connection) noexcept {
    usize first = 0;
    usize last = sorted.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (sorted[middle].connection < connection) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < sorted.Size() && sorted[first].connection == connection ? &sorted[first]
                                                                           : nullptr;
}

void AddValue(NetMetricsValues& values, double value) noexcept {
    const float kept = static_cast<float>(value);
    // 자리는 앞에서 잡았다.
    (void)values.values.TryPushBack(kept);
    values.maximum = math::Max(values.maximum, kept);
}

// 견주기 위한 모양이다. 상대 경로는 작업 폴더에 붙이고, Windows에서는 대소문자를 가리지 않는다.
// 풀 수 없는 경로는 그대로 둔다. 오류: OutOfMemory.
Result<String> ComparablePath(StringView path) noexcept {
    char working[2'048];
    usize workingBytes = 0;
    if (!platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                        sizeof(working), workingBytes)) {
        workingBytes = 0;
    }

    auto whole = Path::MakeAbsolute(NetAllocator(), StringView(working, workingBytes), path);
    if (!whole && whole.Error() != ErrorCode::OutOfMemory) {
        whole = Path::Normalize(NetAllocator(), path);
    }

    if (!whole && whole.Error() != ErrorCode::OutOfMemory) {
        String same(NetAllocator());
        if (auto copied = same.TryAssign(path); !copied) {
            return Result<String>::Failure(copied.Error());
        }

        whole = Result<String>::Success(Move(same));
    }

    if (whole && Path::HostStyle() == PathStyle::Windows) {
        whole.Value().ToLowerAscii();
    }

    return whole;
}

// 두 설정이 한 파일을 가리키는지다. 빈 것은 파일이 아니다. 링크로 이어진 것은 알지 못한다. 오류:
// OutOfMemory.
Result<bool> IsSameFile(StringView left, StringView right) noexcept {
    if (left.IsEmpty() || right.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    auto one = ComparablePath(left);
    if (!one) {
        return Result<bool>::Failure(one.Error());
    }

    auto other = ComparablePath(right);
    return other ? Result<bool>::Success(one.Value().View() == other.Value().View())
                 : Result<bool>::Failure(other.Error());
}

} // namespace

struct NetMetrics::Impl {
    explicit Impl(NetEndpoint& target) noexcept : endpoint(target) {
    }

    // 지금을 구간의 시작으로 삼는다.
    void Begin(uint64 nowNs) noexcept;
    // 빈 묶음을 마련한다. 쓰는 쪽이 밀렸으면 버릴 자리에 채운다.
    void Prepare() noexcept;
    // 지금 묶음에 간격만큼의 tick이 들 자리를 잡는다. 모은 것은 그대로 둔다.
    void ReserveTicks() noexcept;
    void SampleConnections(NetMetricsBatch& batch, bool isEnd) noexcept;
    void MeasureTraffic(NetMetricsBatch& batch, uint64 nowNs) noexcept;
    void MeasureTotals(NetMetricsBatch& batch) noexcept;
    // 마지막으로 있던 월드의 이름을 기억한다. 비었으면 그대로 둔다.
    void KeepWorld(StringView name) noexcept {
        if (!name.IsEmpty()) {
            const StringView kept = CutMetricsName(name);
            platform::MemoryCopy(world, kept.Data(), kept.ByteCount());
            worldBytes = kept.ByteCount();
        }
    }

    // 구간을 끝내고 넘긴다. 버렸으면 거짓이다.
    bool Emit(const NetMetricsState& state, uint64 nowNs, bool isFinal) noexcept;

    NetMetricsBatch& Batch() noexcept {
        return borrowed != nullptr ? *borrowed : spare;
    }

    uint64 IntervalNs() const noexcept {
        return NetMsToNs(intervalMs);
    }

    uint64 Total(Counted counted) const noexcept {
        const NetStat* const stat = countedStats[static_cast<usize>(counted)];
        return stat != nullptr ? endpoint.Stats().LifetimeTotal(*stat) : 0;
    }

    NetEndpoint& endpoint;
    NetMetricsWriter writer;
    NetMetricsBatch* borrowed = nullptr;
    NetMetricsBatch spare;

    const NetStat* countedStats[CountedCount] = {};
    const NetStat* joinStats[NetMetricsJoinValueCount] = {};
    const NetStat* starvedStat = nullptr;

    uint32 intervalMs = 0;
    uint32 stopTimeoutMs = 0;
    bool keepsSamples = false;
    uint64 beginNs = 0;
    uint64 sampledNs = 0;
    uint64 sequence = 0;
    bool isBehindTold = false;
    char world[NetMetricsNameBytes] = {};
    usize worldBytes = 0;

    // 구간이 시작한 때의 누적값이다.
    uint64 countedBefore[CountedCount] = {};
    NetHistogram joinsBefore[NetMetricsJoinValueCount];
    Array<uint64> faultsBefore{NetAllocator()};
    uint64 cpuBefore = 0;
    bool hasCpuBefore = false;
    // 연결 번호로 정렬돼 있다.
    Array<Traffic> trafficBefore{NetAllocator()};
    Array<Traffic> traffic{NetAllocator()};
};

void NetMetrics::Impl::Begin(uint64 nowNs) noexcept {
    beginNs = nowNs;
    sampledNs = nowNs;
    // 첫 구간의 기준이다. 뒤의 구간은 앞 묶음을 만들며 옮긴다.
    MeasureTotals(spare);
    MeasureTraffic(spare, nowNs);
    Prepare();
}

void NetMetrics::Impl::Prepare() noexcept {
    // 껐다 켰으면 채우던 것이 남아 있다.
    borrowed = borrowed != nullptr ? borrowed : writer.TryBorrow();
    NetMetricsBatch& batch = Batch();
    batch.Clear();
    (void)batch.faults.TryReserve(writer.Identity().faults.Size());
    ReserveTicks();
}

void NetMetrics::Impl::ReserveTicks() noexcept {
    const auto ticks =
        static_cast<usize>(ceil(intervalMs * 1e-3 * writer.Identity().tickRate * TickRoom));
    NetMetricsBatch& batch = Batch();
    // 자리가 없으면 그 값만 빠진다. 넣지 못한 tick은 unsampled로 센다.
    (void)batch.tickMs.TryReserve(ticks);
    (void)batch.networkMs.TryReserve(ticks);
}

// 값마다 자리를 잡고 채운다. 구간의 끝이 아니면 최댓값만 남긴다.
void NetMetrics::Impl::SampleConnections(NetMetricsBatch& batch, bool isEnd) noexcept {
    const uint32 most = math::Max(endpoint.ConnectionCount(), writer.Identity().maxPlayers);
    for (NetMetricsValues* values :
         {&batch.rttMs, &batch.lossPct, &batch.rateBps, &batch.starved}) {
        values->values.Clear();
        if (!values->values.TryReserve(most)) {
            return;
        }
    }

    const uint64 nowNs = endpoint.NowNs();
    endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
        if (connection.State() != NetConnectionState::Open) {
            return;
        }

        if (connection.Rtt().HasSample()) {
            AddValue(batch.rttMs, static_cast<double>(connection.Rtt().SmoothedNs()) * MsPerNs);
        }

        AddValue(batch.lossPct, connection.LossPercent(nowNs));
        AddValue(batch.rateBps, connection.SendRate() * NetMetricsBitsPerByte);
        if (starvedStat != nullptr && connection.Stats().HasValue(*starvedStat)) {
            AddValue(batch.starved, connection.Stats().Value(*starvedStat));
        }
    });

    if (!isEnd) {
        for (NetMetricsValues* values :
             {&batch.rttMs, &batch.lossPct, &batch.rateBps, &batch.starved}) {
            values->values.Clear();
        }
    }
}

void NetMetrics::Impl::MeasureTraffic(NetMetricsBatch& batch, uint64 nowNs) noexcept {
    traffic.Clear();
    const uint32 most = math::Max(endpoint.ConnectionCount(), writer.Identity().maxPlayers);
    bool hasRoom = static_cast<bool>(traffic.TryReserve(most));
    for (NetMetricsValues* values :
         {&batch.sentBps, &batch.recvBps, &batch.sentPps, &batch.recvPps}) {
        hasRoom = values->values.TryReserve(most) && hasRoom;
    }

    if (!hasRoom) {
        // 기준을 그대로 두면 다음 값이 그만큼 긴 시간의 평균이 된다.
        return;
    }

    endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
        if (connection.State() != NetConnectionState::Open) {
            return;
        }

        const NetStatBlock& stats = connection.Stats();
        Traffic now;
        now.connection = connection.Id();
        now.startNs = nowNs;
        now.sentBytes = stats.Total(StatPacketSentBytes);
        now.recvBytes = stats.Total(StatPacketRecvBytes);
        now.sentPackets = stats.Total(StatPacketSent);
        now.recvPackets = stats.Total(StatPacketRecv);
        (void)traffic.TryPushBack(now); // 자리를 앞에서 잡았다

        Traffic before;
        before.startNs = connection.StartNs();
        if (const Traffic* const found = FindTraffic(trafficBefore.View(), now.connection)) {
            before = *found;
        }

        if (nowNs < before.startNs || nowNs - before.startNs < SampleIntervalNs) {
            return;
        }

        const double seconds = static_cast<double>(nowNs - before.startNs) * NetMetricsSecondsPerNs;
        const auto header =
            static_cast<uint64>(NetWireHeaderBytes(connection.RemoteAddress().Kind()));
        const uint64 sent = now.sentPackets - before.sentPackets;
        const uint64 received = now.recvPackets - before.recvPackets;
        const uint64 sentWire = now.sentBytes - before.sentBytes + sent * header;
        const uint64 recvWire = now.recvBytes - before.recvBytes + received * header;
        AddValue(batch.sentBps, static_cast<double>(sentWire) * NetMetricsBitsPerByte / seconds);
        AddValue(batch.recvBps, static_cast<double>(recvWire) * NetMetricsBitsPerByte / seconds);
        AddValue(batch.sentPps, static_cast<double>(sent) / seconds);
        AddValue(batch.recvPps, static_cast<double>(received) / seconds);
    });

    algo::Sort(traffic.View(), [](const Traffic& left, const Traffic& right) noexcept {
        return left.connection < right.connection;
    });
    // 앞 묶음의 목록은 자리를 되쓰려고 돌려 쓴다.
    Array<Traffic> last = Move(trafficBefore);
    trafficBefore = Move(traffic);
    traffic = Move(last);
}

void NetMetrics::Impl::MeasureTotals(NetMetricsBatch& batch) noexcept {
    uint64 added[CountedCount] = {};
    for (usize index = 0; index < CountedCount; ++index) {
        const uint64 total = Total(static_cast<Counted>(index));
        added[index] = total - countedBefore[index];
        countedBefore[index] = total;
    }

    const auto take = [&added](Counted counted) noexcept {
        return added[static_cast<usize>(counted)];
    };
    batch.overrunTicks = take(Counted::Overrun);
    batch.droppedTicks = take(Counted::Dropped);
    batch.laneNs = take(Counted::LaneNs);
    batch.sentDatagrams = take(Counted::SentDatagrams);
    batch.recvDatagrams = take(Counted::RecvDatagrams);
    batch.sentBytes = take(Counted::SentBytes);
    batch.recvBytes = take(Counted::RecvBytes);
    batch.sentWireBytes = take(Counted::SentWireBytes);
    batch.recvWireBytes = take(Counted::RecvWireBytes);
    batch.rpcsReceived = take(Counted::RpcsReceived);
    batch.joins = take(Counted::Joins);
    for (usize index = 0; index < NetMetricsJoinValueCount; ++index) {
        if (joinStats[index] != nullptr) {
            const NetHistogram total = endpoint.Stats().LifetimeDistribution(*joinStats[index]);
            const NetHistogram within = total.Since(joinsBefore[index]);
            batch.joined[index] = {.count = within.Count(),
                                   .p50 = within.Quantile(0.50),
                                   .p95 = within.Quantile(0.95),
                                   .maximum = within.maximum};
            joinsBefore[index] = total;
        }
    }

    // 자리가 없어도 기준은 옮긴다.
    const Array<const NetStat*>& faults = writer.Identity().faults;
    const bool hasRoom = static_cast<bool>(batch.faults.TryResize(faults.Size()));
    for (usize index = 0; index < faults.Size(); ++index) {
        const uint64 total = endpoint.Stats().LifetimeTotal(*faults[index]);
        if (hasRoom) {
            batch.faults[index] = total - faultsBefore[index];
        }

        faultsBefore[index] = total;
    }

    uint64 cpu = 0;
    const bool hasCpu = platform::TryProcessCpuTime(cpu);
    batch.hasProcessCpu = hasCpu && hasCpuBefore;
    batch.processCpuNs = batch.hasProcessCpu ? cpu - cpuBefore : 0;
    cpuBefore = cpu;
    hasCpuBefore = hasCpu;
}

bool NetMetrics::Impl::Emit(const NetMetricsState& state, uint64 nowNs, bool isFinal) noexcept {
    NetMetricsBatch& batch = Batch();
    batch.time = DateTime::UtcNow();
    batch.sequence = sequence++;
    batch.seconds = static_cast<double>(nowNs - beginNs) * NetMetricsSecondsPerNs;
    batch.isFinal = isFinal;
    KeepWorld(state.world);
    // 끝낼 때는 이미 월드를 닫았다. 마지막으로 있던 것을 적는다.
    batch.worldBytes = !state.world.IsEmpty() || isFinal ? worldBytes : 0;
    platform::MemoryCopy(batch.world, world, batch.worldBytes);
    batch.workers = state.workers;
    batch.bots = state.bots;
    batch.players = state.players;
    batch.objects = state.objects;
    batch.connections = endpoint.ConnectionCount();
    batch.netBytes = NetAllocationStats().liveBytes;
    batch.hasProcessBytes = platform::TryProcessResidentMemory(batch.processBytes);
    MeasureTotals(batch);
    SampleConnections(batch, true);
    MeasureTraffic(batch, nowNs);
    beginNs = nowNs;
    sampledNs = nowNs;
    const bool isPosted = borrowed != nullptr;
    if (isPosted) {
        writer.Post(*borrowed);
        borrowed = nullptr;
        isBehindTold = false;
    } else if (!isBehindTold) {
        isBehindTold = true;
        Log::Warning(LogNet,
                     "Server metrics are written too slowly; batches from {Sequence} are "
                     "dropped until the writer catches up",
                     batch.sequence);
    }

    return isPosted;
}

NetMetrics::NetMetrics() noexcept = default;

NetMetrics::~NetMetrics() noexcept = default;

Result<void> NetMetrics::TryStart(NetEndpoint& endpoint, const NetMetricsDesc& desc) noexcept {
    if (endpoint_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto made = UniquePtr<Impl>::TryMake(NetAllocator(), endpoint);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Impl& impl = *made.Value();
    impl.stopTimeoutMs = desc.settings.stopTimeoutMs;
    impl.keepsSamples = desc.settings.keepsSamples && !desc.settings.filePath.IsEmpty();
    NetMetricsIdentity identity;
    identity.run = desc.run;
    identity.maxPlayers = desc.maxPlayers;
    identity.tickRate = desc.tickRate;
    identity.port = endpoint.LocalAddress().Port();
    auto ready = identity.serverName.TryAssign(CutMetricsName(desc.serverName));
    if (ready) {
        ready = identity.build.TryAssign(CutMetricsName(desc.build));
    }

    if (ready) {
        ready = identity.configuration.TryAssign(CutMetricsName(desc.configuration));
    }

    if (ready) {
        ready = CollectFaults(identity.faults);
    }

    if (ready) {
        ready = impl.faultsBefore.TryResize(identity.faults.Size());
    }

    if (!ready) {
        return ready;
    }

    for (usize index = 0; index < CountedCount; ++index) {
        impl.countedStats[index] = FindStat(CountedNames[index], NetStatKind::Counter);
    }

    for (usize index = 0; index < NetMetricsJoinValueCount; ++index) {
        impl.joinStats[index] = FindStat(JoinStatNames[index], NetStatKind::Histogram);
    }

    const NetStat* const starved = FindStat("net.priority.starved", NetStatKind::Gauge);
    impl.starvedStat =
        starved != nullptr && starved->Scope() == NetStatScope::Connection ? starved : nullptr;

    NetMetricsWriterDesc writer;
    writer.filePath = desc.settings.filePath;
    writer.keepsSamples = impl.keepsSamples;
    writer.levelsPath = desc.settings.levelsPath;
    auto isShared = IsSameFile(writer.levelsPath, writer.filePath);
    if (!isShared) {
        return Result<void>::Failure(isShared.Error());
    }

    if (isShared.Value()) {
        Log::Error(LogNet,
                   "net.levels.file and net.metrics.file are the same file, {Path}; the list of "
                   "levels is not written",
                   writer.levelsPath);
        writer.levelsPath = {};
    }

    writer.files = desc.files;
    if (desc.settings.prefix.ByteCount() > NetMetricsMaxPrefixBytes) {
        Log::Error(LogNet,
                   "net.metrics.prefix is longer than {Limit} bytes; nothing is sent to "
                   "statsd",
                   NetMetricsMaxPrefixBytes);
    } else if (!desc.settings.statsd.IsEmpty()) {
        auto address = NetAddress::TryParse(desc.settings.statsd);
        if (address && address.Value().Port() != 0) {
            writer.statsd = address.Value();
        } else {
            Log::Error(LogNet,
                       "net.metrics.statsd needs an IP address and a port, not '{Text}'; "
                       "nothing is sent to statsd",
                       desc.settings.statsd);
        }
    }

    StringBuilder<> prefix(NetAllocator());
    if (desc.settings.prefix.IsEmpty()) {
        StringBuilder<> machine(NetAllocator());
        if (!AppendNetMachineName(machine)) {
            machine.Clear();
            (void)machine.TryAppend("unknown");
        }

        ready = prefix.TryAppend("rocks.");
        if (ready) {
            ready = AppendStatsdName(prefix, machine.View(), true);
        }

        if (ready) {
            ready = prefix.TryAppendFormat(".{}", identity.port);
        }

        if (!ready) {
            return ready;
        }

        writer.statsdPrefix = prefix.View();
    } else {
        writer.statsdPrefix = desc.settings.prefix;
    }

    if (auto started = impl.writer.TryStart(writer, Move(identity)); !started) {
        return started;
    }

    impl_ = Move(made.Value());
    endpoint_ = &endpoint;
    SetInterval(desc.settings.intervalMs);
    return Result<void>::Success();
}

uint64 NetMetrics::BatchCount() const noexcept {
    return impl_ ? impl_->sequence : 0;
}

void NetMetrics::SetInterval(uint32 intervalMs) noexcept {
    if (endpoint_ == nullptr) {
        return;
    }

    const uint32 wanted = IntervalWithin(intervalMs, impl_->keepsSamples);
    if (wanted == impl_->intervalMs) {
        return;
    }

    const bool wasOff = impl_->intervalMs == 0;
    impl_->intervalMs = wanted;
    if (wasOff) {
        impl_->Begin(endpoint_->NowNs());
    } else if (wanted != 0) {
        impl_->ReserveTicks();
    }
}

void NetMetrics::NoteTick(const NetStageTimes& stages, uint64 tickNs) noexcept {
    if (endpoint_ == nullptr || impl_->intervalMs == 0) {
        return;
    }

    NetMetricsBatch& batch = impl_->Batch();
    ++batch.tickCount;
    const auto add = [](Array<float>& values, double& maximum, uint64 elapsedNs) noexcept {
        const double value = static_cast<double>(elapsedNs) * MsPerNs;
        maximum = math::Max(maximum, value);
        const bool hasRoom = values.Size() < values.Capacity();
        return hasRoom && values.TryPushBack(static_cast<float>(value));
    };
    bool isKept = add(batch.networkMs, batch.maxNetworkMs, stages.TotalNs());
    if (tickNs != 0) {
        isKept = add(batch.tickMs, batch.maxTickMs, tickNs) && isKept;
    }

    batch.unsampledTicks += isKept ? 0 : 1;
    for (usize index = 0; index < NetStageCount; ++index) {
        batch.stageNs[index] += stages.CpuNs(static_cast<NetStage>(index));
    }
}

void NetMetrics::Update(const NetMetricsState& state) noexcept {
    if (endpoint_ == nullptr || impl_->intervalMs == 0) {
        return;
    }

    impl_->KeepWorld(state.world);
    const uint64 nowNs = endpoint_->NowNs();
    if (nowNs - impl_->beginNs >= impl_->IntervalNs()) {
        droppedBatches_ += impl_->Emit(state, nowNs, false) ? 0 : 1;
        impl_->Prepare();
    } else if (nowNs - impl_->sampledNs >= SampleIntervalNs) {
        impl_->sampledNs = nowNs;
        impl_->SampleConnections(impl_->Batch(), false);
    }
}

bool NetMetrics::WritesLevels() const noexcept {
    return impl_ && impl_->writer.WritesLevels();
}

void NetMetrics::PostLevels(UniquePtr<NetMetricsDocument>&& levels) noexcept {
    ROCKS_ASSERT(impl_);
    impl_->writer.PostLevels(Move(levels));
}

void NetMetrics::Finish(const NetMetricsState& state) noexcept {
    if (endpoint_ == nullptr) {
        return;
    }

    if (impl_->intervalMs != 0) {
        droppedBatches_ += impl_->Emit(state, endpoint_->NowNs(), true) ? 0 : 1;
    }

    (void)impl_->writer.Stop(impl_->stopTimeoutMs);
    impl_.Reset();
    endpoint_ = nullptr;
}

} // namespace rocks::net
