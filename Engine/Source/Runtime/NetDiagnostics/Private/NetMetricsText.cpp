#include "NetMetricsText.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <math.h>

namespace rocks::net {

void NetMetricsBatch::Clear() noexcept {
    // 새 값에 배열의 자리만 옮긴다. 더한 필드를 빠뜨리지 않는다.
    NetMetricsBatch empty;
    const auto keep = [](auto& from, auto& to) noexcept {
        from.Clear();
        to = Move(from);
    };
    keep(tickMs, empty.tickMs);
    keep(networkMs, empty.networkMs);
    keep(faults, empty.faults);
    keep(sentBps.values, empty.sentBps.values);
    keep(recvBps.values, empty.recvBps.values);
    keep(sentPps.values, empty.sentPps.values);
    keep(recvPps.values, empty.recvPps.values);
    keep(rttMs.values, empty.rttMs.values);
    keep(lossPct.values, empty.lossPct.values);
    keep(rateBps.values, empty.rateBps.values);
    keep(starved.values, empty.starved.values);
    *this = Move(empty);
}

namespace {

constexpr double MiB = 1024.0 * 1024.0;
constexpr double MbitPerByte = NetMetricsBitsPerByte * 1e-6;

// 뒤에 붙는 cut과 괄호, 줄바꿈의 자리다.
constexpr usize LineTailBytes = 48;
constexpr uint64 LineVersion = 1;

constexpr StringView StatPrefix = "net.";

constexpr StringView StageNames[NetStageCount] = {
    "receive.socket", "receive.process", "send.prepare", "send.capture", "send.judge",
    "send.apply",     "send.share",      "send.write",   "send.flush",   "send.finish"};

constexpr StringView JoinNames[NetMetricsJoinValueCount] = {"handshake_ms", "sync_ms", "levels_ms",
                                                            "sync_bytes", "sync_objects"};

StringView FaultName(const NetStat& stat) noexcept {
    const StringView name = stat.Name();
    const usize skipped = name.StartsWith(StatPrefix) ? StatPrefix.ByteCount() : 0;
    return StringView(name.Data() + skipped, name.ByteCount() - skipped);
}

// 읽는 데 쓸모 있는 만큼만 남긴다. 줄의 길이가 정해진다.
double Rounded(double value) noexcept {
    constexpr double Most = 1e12;
    constexpr double Steps = 1e4;
    return isfinite(value) ? round(math::Clamp(value, -Most, Most) * Steps) / Steps : 0.0;
}

// 정렬한 값의 분위다. 실제로 있던 값 하나를 돌려준다(nearest rank).
double QuantileOf(Span<const float> sorted, double fraction) noexcept {
    if (sorted.IsEmpty()) {
        return 0.0;
    }

    const double rank = ceil(fraction * static_cast<double>(sorted.Size()));
    const usize index = rank > 1.0 ? static_cast<usize>(rank) - 1 : 0;
    return static_cast<double>(sorted[math::Min(index, sorted.Size() - 1)]);
}

double MeanOf(Span<const float> values) noexcept {
    double sum = 0.0;
    for (const float value : values) {
        sum += static_cast<double>(value);
    }

    return values.IsEmpty() ? 0.0 : sum / static_cast<double>(values.Size());
}

// 묶음의 칸을 차례로 받는다. JSON과 statsd가 같은 칸을 갖는다.
class Fields {
public:
    virtual void Begin(StringView name) noexcept = 0;
    virtual void End() noexcept = 0;
    // 끝난 때의 값이거나 분포의 값이다.
    virtual void Gauge(StringView name, double value) noexcept = 0;
    virtual void Whole(StringView name, uint64 value) noexcept = 0;
    // 구간에 생긴 수다.
    virtual void Count(StringView name, uint64 value) noexcept = 0;
    virtual void Text(StringView name, StringView value) noexcept = 0;

protected:
    ~Fields() = default;
};

void VisitServer(const NetMetricsIdentity& identity, const NetMetricsBatch& batch,
                 Fields& out) noexcept {
    out.Begin("server");
    out.Text("name", identity.serverName.View());
    out.Whole("port", identity.port);
    out.Text("world", StringView(batch.world, batch.worldBytes));
    out.Text("build", identity.build.View());
    out.Text("configuration", identity.configuration.View());
    out.Whole("tick_rate", identity.tickRate);
    out.Whole("workers", batch.workers);
    out.Whole("max_players", identity.maxPlayers);
    out.Whole("bots", batch.bots);
    out.End();
}

void VisitTickTime(StringView name, Array<float>& values, double maximum, Fields& out) noexcept {
    if (values.IsEmpty()) {
        return;
    }

    algo::Sort(values.View());
    out.Begin(name);
    out.Gauge("p50", QuantileOf(values.View(), 0.50));
    out.Gauge("p99", QuantileOf(values.View(), 0.99));
    out.Gauge("max", maximum);
    out.End();
}

void VisitTicks(NetMetricsBatch& batch, Fields& out) noexcept {
    out.Begin("tick");
    VisitTickTime("duration_ms", batch.tickMs, batch.maxTickMs, out);
    VisitTickTime("network_ms", batch.networkMs, batch.maxNetworkMs, out);
    if (batch.seconds > 0.0) {
        out.Gauge("hz", static_cast<double>(batch.tickCount) / batch.seconds);
    }

    out.Count("count", batch.tickCount);
    if (batch.unsampledTicks != 0) {
        out.Count("unsampled", batch.unsampledTicks);
    }

    out.Count("overrun", batch.overrunTicks);
    out.Count("dropped", batch.droppedTicks);
    out.End();
}

void VisitCost(const NetMetricsBatch& batch, Fields& out) noexcept {
    out.Begin("cpu");
    if (batch.hasProcessCpu) {
        out.Gauge("process_s", static_cast<double>(batch.processCpuNs) * NetMetricsSecondsPerNs);
    }

    out.Gauge("lane_s", static_cast<double>(batch.laneNs) * NetMetricsSecondsPerNs);
    uint64 networkNs = 0;
    for (const uint64 stage : batch.stageNs) {
        networkNs += stage;
    }

    out.Gauge("network_s", static_cast<double>(networkNs) * NetMetricsSecondsPerNs);
    out.Begin("stage");
    for (usize index = 0; index < NetStageCount; ++index) {
        out.Gauge(StageNames[index],
                  static_cast<double>(batch.stageNs[index]) * NetMetricsSecondsPerNs);
    }

    out.End();
    out.End();

    out.Begin("memory");
    out.Whole("net_bytes", batch.netBytes);
    if (batch.hasProcessBytes) {
        out.Whole("process_bytes", batch.processBytes);
    }

    out.End();
}

void VisitTraffic(const NetMetricsBatch& batch, Fields& out) noexcept {
    out.Begin("traffic");
    out.Count("sent_datagrams", batch.sentDatagrams);
    out.Count("recv_datagrams", batch.recvDatagrams);
    out.Count("sent_bytes", batch.sentBytes);
    out.Count("recv_bytes", batch.recvBytes);
    out.Count("sent_wire_bytes", batch.sentWireBytes);
    out.Count("recv_wire_bytes", batch.recvWireBytes);
    out.Count("rpcs_received", batch.rpcsReceived);
    out.End();
}

void VisitConnections(NetMetricsBatch& batch, Fields& out) noexcept {
    struct Value {
        StringView name;
        NetMetricsValues* values;
        bool hasMean;
    };

    const Value values[] = {
        {"sent_bps", &batch.sentBps, true},  {"recv_bps", &batch.recvBps, true},
        {"sent_pps", &batch.sentPps, true},  {"recv_pps", &batch.recvPps, true},
        {"rtt_ms", &batch.rttMs, false},     {"loss_pct", &batch.lossPct, false},
        {"rate_bps", &batch.rateBps, false}, {"starved", &batch.starved, false}};
    bool isBegun = false;
    for (const Value& value : values) {
        Array<float>& items = value.values->values;
        if (items.IsEmpty()) {
            continue;
        }

        if (!isBegun) {
            out.Begin("conn");
            isBegun = true;
        }

        algo::Sort(items.View());
        out.Begin(value.name);
        if (value.hasMean) {
            out.Gauge("mean", MeanOf(items.View()));
        }

        out.Gauge("p50", QuantileOf(items.View(), 0.50));
        out.Gauge("p95", QuantileOf(items.View(), 0.95));
        out.Gauge("max", static_cast<double>(math::Max(value.values->maximum, items.Last())));
        out.End();
    }

    if (isBegun) {
        out.End();
    }
}

void VisitJoins(const NetMetricsBatch& batch, Fields& out) noexcept {
    if (batch.joins == 0) {
        return;
    }

    out.Begin("join");
    out.Count("accepted", batch.joins);
    for (usize index = 0; index < NetMetricsJoinValueCount; ++index) {
        const NetMetricsSpread& spread = batch.joined[index];
        if (spread.count != 0) {
            out.Begin(JoinNames[index]);
            out.Count("count", spread.count);
            out.Gauge("p50", spread.p50);
            out.Gauge("p95", spread.p95);
            out.Gauge("max", spread.maximum);
            out.End();
        }
    }

    out.End();
}

// faults를 뺀 모든 칸이다.
void VisitFields(const NetMetricsIdentity& identity, NetMetricsBatch& batch, Fields& out) noexcept {
    VisitServer(identity, batch, out);
    out.Whole("players", batch.players);
    out.Whole("connections", batch.connections);
    out.Whole("objects", batch.objects);
    VisitTicks(batch, out);
    VisitCost(batch, out);
    VisitTraffic(batch, out);
    VisitConnections(batch, out);
    VisitJoins(batch, out);
}

// 실패는 JsonWriter가 기억해 Finish가 돌려준다.
class JsonFields final : public Fields {
public:
    explicit JsonFields(JsonWriter& writer) noexcept : writer_(writer) {
    }

    void Begin(StringView name) noexcept override {
        (void)writer_.Key(name);
        (void)writer_.BeginObject();
    }

    void End() noexcept override {
        (void)writer_.EndObject();
    }

    void Gauge(StringView name, double value) noexcept override {
        (void)writer_.Key(name);
        (void)writer_.Double(Rounded(value));
    }

    void Whole(StringView name, uint64 value) noexcept override {
        (void)writer_.Key(name);
        (void)writer_.UInt64(value);
    }

    void Count(StringView name, uint64 value) noexcept override {
        Whole(name, value);
    }

    void Text(StringView name, StringView value) noexcept override {
        (void)writer_.Key(name);
        (void)writer_.String(value);
    }

private:
    JsonWriter& writer_;
};

class StatsdFields final : public Fields {
public:
    StatsdFields(StringView prefix, NetMetricsStatsdSink& sink) noexcept : sink_(sink) {
        (void)path_.TryAppend(prefix);
    }

    void Begin(StringView name) noexcept override {
        if (depth_ < MaxDepth) {
            sizes_[depth_] = path_.ByteCount();
        }

        ++depth_;
        (void)path_.TryAppend(".");
        (void)path_.TryAppend(name);
    }

    void End() noexcept override {
        --depth_;
        if (depth_ < MaxDepth) {
            path_.RewindTo(sizes_[depth_], false);
        }
    }

    void Gauge(StringView name, double value) noexcept override {
        Add(name, Rounded(value), "g");
    }

    void Whole(StringView name, uint64 value) noexcept override {
        Add(name, value, "g");
    }

    void Count(StringView name, uint64 value) noexcept override {
        Add(name, value, "c");
    }

    void Text(StringView, StringView) noexcept override {
    }

    void Flush() noexcept {
        if (text_.ByteCount() != 0) {
            sink_.OnDatagram(text_.View());
            text_.Clear();
        }
    }

private:
    static constexpr usize MaxDepth = 4;
    static constexpr usize MaxPathBytes = 512;

    template <class Value>
    void Add(StringView name, Value value, StringView kind) noexcept {
        if (!TryAddLine(name, value, kind)) {
            // 줄 사이에서만 나눈다. 혼자서도 넘치는 줄은 버린다.
            Flush();
            (void)TryAddLine(name, value, kind);
        }
    }

    template <class Value>
    bool TryAddLine(StringView name, Value value, StringView kind) noexcept {
        const usize before = text_.ByteCount();
        (void)text_.TryAppendFormat("{}.{}:{}|{}\n", path_.View(), name, value, kind);
        const bool isWhole = !text_.Truncated();
        if (!isWhole) {
            text_.RewindTo(before, false);
        }

        return isWhole;
    }

    NetMetricsStatsdSink& sink_;
    char pathStorage_[MaxPathBytes];
    char textStorage_[NetMetricsMaxStatsdBytes];
    FixedStringBuilder path_{Span<char>(pathStorage_)};
    FixedStringBuilder text_{Span<char>(textStorage_)};
    usize sizes_[MaxDepth] = {};
    usize depth_ = 0;
};

} // namespace

Result<void> WriteNetMetricsLine(const NetMetricsIdentity& identity, NetMetricsBatch& batch,
                                 StringBuilderBase& line) noexcept {
    JsonWriterOptions options;
    options.compact = true;
    options.fixedFrames = true;
    options.detectDuplicateKeys = false;
    JsonWriter writer(line, options);
    JsonFields fields(writer);
    char run[20];
    FixedStringBuilder runText{Span<char>(run)};
    (void)runText.TryAppendFormat("{:016x}", identity.run);
    char time[40];
    FixedStringBuilder timeText{Span<char>(time)};
    (void)timeText.TryAppendFormat("{:ms}", batch.time);

    (void)writer.BeginObject();
    fields.Whole("v", LineVersion);
    fields.Text("time", timeText.View());
    fields.Text("run", runText.View());
    fields.Whole("seq", batch.sequence);
    fields.Gauge("seconds", batch.seconds);
    if (batch.isFinal) {
        (void)writer.Key("final");
        (void)writer.Bool(true);
    }

    VisitFields(identity, batch, fields);

    uint32 cut = 0;
    bool isBegun = false;
    for (usize index = 0; index < math::Min(batch.faults.Size(), identity.faults.Size()); ++index) {
        const uint64 count = batch.faults[index];
        if (count == 0) {
            continue;
        }

        // 따옴표 둘과 쌍점, 쉼표, 가장 긴 수, 첫 항목이면 faults의 이름까지다.
        constexpr usize EntryBytes = 24 + 12;
        const StringView name = FaultName(*identity.faults[index]);
        if (cut != 0 || line.ByteCount() + name.ByteCount() + EntryBytes + LineTailBytes >
                            NetMetricsMaxLineBytes) {
            ++cut;
            continue;
        }

        if (!isBegun) {
            fields.Begin("faults");
            isBegun = true;
        }

        fields.Count(name, count);
    }

    if (isBegun) {
        fields.End();
    }

    if (cut != 0) {
        fields.Whole("cut", cut);
    }

    (void)writer.EndObject();
    auto finished = writer.Finish();
    if (finished && line.Truncated()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return finished;
}

Result<void> WriteNetMetricsSamples(const NetMetricsBatch& batch,
                                    StringBuilderBase& text) noexcept {
    const auto append = [&text](const Array<float>& values) noexcept {
        StringView separator;
        for (const float value : values) {
            text.AppendFormat("{}{:.4f}", separator, value);
            separator = ",";
        }
    };
    text.AppendFormat(",\"samples\":{{\"tick_ms\":[");
    append(batch.tickMs);
    text.AppendFormat("],\"network_ms\":[");
    append(batch.networkMs);
    text.AppendFormat("]}}}}\n");
    return text.Status();
}

void WriteNetMetricsStatsd(const NetMetricsIdentity& identity, NetMetricsBatch& batch,
                           StringView prefix, NetMetricsStatsdSink& sink) noexcept {
    StatsdFields fields(prefix, sink);
    VisitFields(identity, batch, fields);
    fields.Begin("faults");
    for (usize index = 0; index < math::Min(batch.faults.Size(), identity.faults.Size()); ++index) {
        if (batch.faults[index] != 0) {
            fields.Count(FaultName(*identity.faults[index]), batch.faults[index]);
        }
    }

    fields.End();
    fields.Flush();
}

StringView CutMetricsName(StringView name) noexcept {
    usize written = 0;
    usize kept = 0;
    for (usize index = 0; index < name.ByteCount(); ++index) {
        const auto letter = static_cast<uint8>(name.Data()[index]);
        // 글자의 첫 byte 앞에서만 자른다.
        if ((letter & 0xC0U) != 0x80U) {
            kept = index;
        }

        written += letter < 0x20 ? 6 : letter == '"' || letter == '\\' ? 2 : 1;
        if (written > NetMetricsNameBytes) {
            return StringView(name.Data(), kept);
        }
    }

    return name;
}

Result<void> AppendStatsdName(StringBuilderBase& out, StringView text, bool isPart) noexcept {
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char letter = text.Data()[index];
        const bool isKept = (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') ||
                            (letter >= '0' && letter <= '9') || letter == '_' || letter == '-' ||
                            (letter == '.' && !isPart);
        const char written = isKept ? letter : '_';
        if (auto added = out.TryAppend(StringView(&written, 1)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NetMetricsSummary::TryReserve(usize ticks, usize faults) noexcept {
    if (auto reserved = tickMs_.TryReserve(ticks); !reserved) {
        return reserved;
    }

    if (auto reserved = networkMs_.TryReserve(ticks); !reserved) {
        return reserved;
    }

    return faults_.TryReserve(faults);
}

void NetMetricsSummary::Add(const NetMetricsBatch& batch) noexcept {
    (void)tickMs_.TryAppend(batch.tickMs.View());
    (void)networkMs_.TryAppend(batch.networkMs.View());
    if (faults_.Size() < batch.faults.Size()) {
        (void)faults_.TryResize(batch.faults.Size());
    }

    for (usize index = 0; index < math::Min(faults_.Size(), batch.faults.Size()); ++index) {
        faults_[index] += batch.faults[index];
    }

    seconds_ += batch.seconds;
    tickCount_ += batch.tickCount;
    overrunTicks_ += batch.overrunTicks;
    droppedTicks_ += batch.droppedTicks;
    sentWireBytes_ += batch.sentWireBytes;
    recvWireBytes_ += batch.recvWireBytes;
    netBytes_ = batch.netBytes;
    players_ = batch.players;
}

void NetMetricsSummary::Take(const NetMetricsIdentity& identity, StringBuilderBase& line) noexcept {
    algo::Sort(tickMs_.View());
    algo::Sort(networkMs_.View());
    const double seconds = seconds_ > 0.0 ? seconds_ : 1.0;
    (void)line.TryAppendFormat(
        "Server metrics over {:.0f} s: {} players, tick p99 {:.2f} ms ({} over budget, {} "
        "dropped), network p99 {:.2f} ms, sent {:.2f} Mbit/s, received {:.2f} Mbit/s, network "
        "memory {:.1f} MiB",
        seconds_, players_, QuantileOf(tickMs_.View(), 0.99), overrunTicks_, droppedTicks_,
        QuantileOf(networkMs_.View(), 0.99),
        static_cast<double>(sentWireBytes_) * MbitPerByte / seconds,
        static_cast<double>(recvWireBytes_) * MbitPerByte / seconds,
        static_cast<double>(netBytes_) / MiB);
    for (usize index = 0; index < math::Min(faults_.Size(), identity.faults.Size()); ++index) {
        if (faults_[index] != 0) {
            (void)line.TryAppendFormat(", {} {}", FaultName(*identity.faults[index]),
                                       faults_[index]);
        }
    }

    tickMs_.Clear();
    networkMs_.Clear();
    faults_.Clear();
    seconds_ = 0.0;
    tickCount_ = 0;
    overrunTicks_ = 0;
    droppedTicks_ = 0;
    sentWireBytes_ = 0;
    recvWireBytes_ = 0;
}

} // namespace rocks::net
