#include <NetDiagnostics/NetDiagnostics.h>

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Core/Assert.h>
#include <Core/Build/BuildInfo.h>
#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Time/DateTime.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatRegistry.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTransport/NetTransportSettings.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/File.h>

#include "NetDiagnosticsCommands.h"
#include "NetDiagnosticsLog.h"

namespace rocks::net {
namespace {

constexpr double DiagnosticsNanosecondsPerMillisecond = 1e6;
constexpr double DiagnosticsNanosecondsPerSecond = 1e9;
constexpr double DiagnosticsBitsPerByte = 8.0;
constexpr double DiagnosticsBitsPerKilobit = 1000.0;
constexpr uint64 DiagnosticsNanosecondsPerMinute = 60'000'000'000;
constexpr uint64 FreezeNanosecondsPerMillisecond = 1'000'000;
// ring이 꺼진 연결을 연속 캡처할 때 잠시 켜는 크기다. tick마다 비우므로 한 tick 치면 된다.
constexpr usize SessionRingBytes = usize{256} << 10;
constexpr usize AddressTextBytes = 96;

const char* StateName(NetConnectionState state) noexcept {
    switch (state) {
    case NetConnectionState::Connecting:
        return "connecting";
    case NetConnectionState::Open:
        return "open";
    case NetConnectionState::Closing:
        return "closing";
    case NetConnectionState::Closed:
        return "closed";
    }

    return "unknown";
}

double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / DiagnosticsNanosecondsPerMillisecond;
}

double Kilobits(uint64 bytes) noexcept {
    return static_cast<double>(bytes) * DiagnosticsBitsPerByte / DiagnosticsBitsPerKilobit;
}

// 10진 숫자만 받는다. 아니면 거짓이다.
bool ParseConnectionId(StringView text, uint32& id) noexcept {
    uint64 value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }

        value = value * 10 + static_cast<uint64>(c - '0');
        if (value > NumericLimits<uint32>::Max()) {
            return false;
        }
    }

    id = static_cast<uint32>(value);
    return !text.IsEmpty();
}

void AddConnectionTo(NetCaptureWriter& writer, const NetConnection& connection,
                     bool maskAddress) noexcept {
    char storage[AddressTextBytes];
    FixedStringBuilder address{Span<char>(storage)};
    (void)connection.RemoteAddress().AppendText(address, maskAddress ? NetAddressText::Masked
                                                                     : NetAddressText::Full);
    NetCaptureConnection described;
    described.id = connection.Id();
    described.startNs = connection.StartNs();
    described.closeReason = connection.CloseReason();
    described.address = address.View();
    writer.AddConnection(described);
}

void AddEventsTo(NetCaptureWriter& writer, const NetConnection& connection) noexcept {
    const NetConnectionEventLog& events = connection.Events();
    for (uint32 index = 0; index < events.Count(); ++index) {
        writer.AddEvent(connection.Id(), events.At(index));
    }
}

Result<void> AppendEvents(StringBuilderBase& out, const NetConnectionEventLog& events,
                          uint64 originNs) noexcept {
    if (events.DroppedCount() != 0) {
        if (auto written =
                out.TryAppendFormat("  ({} older events dropped)\n", events.DroppedCount());
            !written) {
            return written;
        }
    }

    for (uint32 index = 0; index < events.Count(); ++index) {
        if (auto written = out.TryAppend("  "); !written) {
            return written;
        }

        if (auto written = AppendNetConnectionEvent(out, events.At(index), originNs); !written) {
            return written;
        }

        if (auto written = out.TryAppend("\n"); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendConditions(StringBuilderBase& out,
                              const NetSimulationConditions& conditions) noexcept {
    static constexpr const char* Directions[] = {"both", "in", "out"};
    return out.TryAppendFormat(
        "loss {}% burst {} delay {} ms jitter {} ms reorder {}% duplicate {}% corrupt {}% limit {} "
        "B/s direction {}{}\n",
        conditions.lossPercent, conditions.lossBurst, conditions.delayMs, conditions.jitterMs,
        conditions.reorderPercent, conditions.duplicatePercent, conditions.corruptPercent,
        conditions.rateLimitBytesPerSecond, Directions[static_cast<usize>(conditions.direction)],
        conditions.blocked ? " blocked" : "");
}

bool HasAreaPrefix(StringView name, StringView area) noexcept {
    constexpr StringView Root("net.");
    const usize wanted = Root.ByteCount() + area.ByteCount();
    return name.ByteCount() >= wanted &&
           name.SliceBytes(Root.ByteCount(), area.ByteCount()) == area;
}

} // namespace

struct NetDiagnostics::Entry {
    explicit Entry(NetEndpoint& target) noexcept : endpoint(&target), name(NetAllocator()) {
    }

    NetEndpoint* endpoint;
    String name;
};

struct NetDiagnostics::Target {
    const Entry* entry = nullptr;
    NetConnection* connection = nullptr;
    // 이미 끝난 연결이다. connection과 함께 차지 않는다.
    const NetClosedConnection* closed = nullptr;
};

struct NetDiagnostics::Session {
    struct Progress {
        uint32 connection = 0;
        uint64 next = 0; // 다음에 옮길 ring의 누적 번호
        bool enabledRing = false;
    };

    Session() noexcept : label(NetAllocator()), progress(NetAllocator()) {
    }

    NetEndpoint* endpoint = nullptr;
    uint32 connection = 0; // 0이면 끝점 전체
    uint64 startNs = 0;
    uint64 missedPackets = 0; // Update 사이에 ring에서 밀려나 담지 못한 수
    String label;
    NetCaptureWriter writer;
    Array<Progress> progress;
};

NetDiagnostics::NetDiagnostics() noexcept
    : entries_(NetAllocator()), captureDirectory_(NetAllocator()),
      lastCapturePath_(NetAllocator()) {
}

NetDiagnostics::~NetDiagnostics() noexcept {
    ROCKS_ASSERT(!bound_);
    for (UniquePtr<Entry>& entry : entries_) {
        entry->endpoint->SetObserver(nullptr);
    }
}

Result<void> NetDiagnostics::TryInitialize(const NetDiagnosticsDesc& desc) noexcept {
    maxDumpsPerMinute_ = desc.maxDumpsPerMinute;
    tickRate_ = desc.tickRate;
    return captureDirectory_.TryAssign(desc.captureDirectory);
}

Result<void> NetDiagnostics::TryAdd(StringView name, NetEndpoint& endpoint) noexcept {
    if (name.IsEmpty() || name.Find(":", StringComparison::CaseSensitive) != IndexNone) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->endpoint == &endpoint || entry->name.View() == name) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto entry = UniquePtr<Entry>::TryMake(NetAllocator(), endpoint);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (auto named = entry.Value()->name.TryAssign(name); !named) {
        return named;
    }

    if (auto added = entries_.TryPushBack(Move(entry.Value())); !added) {
        return added;
    }

    endpoint.SetObserver(this);
    if (!(simulation_ == NetSimulationConditions{})) {
        ApplySimulation(endpoint);
    }

    return Result<void>::Success();
}

void NetDiagnostics::Remove(NetEndpoint& endpoint) noexcept {
    if (session_ && session_->endpoint == &endpoint) {
        (void)TryStopCapture();
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index]->endpoint == &endpoint) {
            endpoint.SetObserver(nullptr);
            (void)entries_.TryRemoveAt(index);
            return;
        }
    }
}

Result<void> NetDiagnostics::TryBindCommands(config::ConfigContext& context) noexcept {
    ROCKS_ASSERT(!bound_);
    for (cvar::ConsoleCommand* command : net_diagnostics_detail::Commands()) {
        if (auto bound = context.BindCommand(*command, *this); !bound) {
            // 앞서 묶은 것이 없어질 객체를 가리키지 않게 한다.
            UnbindCommands(context);
            return bound;
        }
    }

    bound_ = true;
    return Result<void>::Success();
}

void NetDiagnostics::UnbindCommands(config::ConfigContext& context) noexcept {
    for (cvar::ConsoleCommand* command : net_diagnostics_detail::Commands()) {
        (void)context.UnbindCommand(*command, *this);
    }

    bound_ = false;
}

void NetDiagnostics::SyncSettings() noexcept {
    const NetSimulationConditions wanted = NetSimulationSetting();
    const uint64 seed = NetSimulationSeedSetting();
    if (!(wanted == simulation_) || seed != simulationSeed_) {
        SetSimulation(wanted, seed);
    }

    maxDumpsPerMinute_ = net_diagnostics_detail::MaxDumpsSetting();
    const StringView directory = net_diagnostics_detail::CaptureDirectorySetting();
    if (!(directory == captureDirectory_.View())) {
        (void)captureDirectory_.TryAssign(directory);
    }
}

void NetDiagnostics::Update() noexcept {
    if (bound_) {
        SyncSettings();
    }

    if (!session_) {
        return;
    }

    CollectPackets();
    if (session_->writer.ByteCount() >= MaxCaptureFileBytes) {
        Log::Warning(LogNet, "Continuous capture reached {Bytes} bytes and stops",
                     session_->writer.ByteCount());
        (void)TryStopCapture();
    }
}

void NetDiagnostics::ApplySimulation(NetEndpoint& endpoint) const noexcept {
#if ROCKS_WITH_NET_SIMULATION
    if (NetConditionSimulator* simulator = endpoint.Simulator()) {
        simulator->SetSeed(simulationSeed_);
        simulator->SetConditions(simulation_);
    }
#else
    (void)endpoint;
#endif
}

void NetDiagnostics::SetSimulation(const NetSimulationConditions& conditions,
                                   uint64 seed) noexcept {
    simulation_ = conditions;
    simulationSeed_ = seed;
    for (UniquePtr<Entry>& entry : entries_) {
        ApplySimulation(*entry->endpoint);
    }
}

void NetDiagnostics::FreezeSimulation(uint32 milliseconds) noexcept {
#if ROCKS_WITH_NET_SIMULATION
    for (UniquePtr<Entry>& entry : entries_) {
        if (NetConditionSimulator* simulator = entry->endpoint->Simulator()) {
            simulator->FreezeUntil(entry->endpoint->NowNs() +
                                   uint64{milliseconds} * FreezeNanosecondsPerMillisecond);
        }
    }
#else
    (void)milliseconds;
#endif
}

Result<void>
NetDiagnostics::TrySetConnectionSimulation(StringView target,
                                           const NetSimulationConditions& conditions) noexcept {
    auto found = TryResolve(target, true);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value().connection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

#if ROCKS_WITH_NET_SIMULATION
    if (NetConditionSimulator* simulator = found.Value().entry->endpoint->Simulator()) {
        return simulator->TrySetPeerConditions(found.Value().connection->RemoteAddress(),
                                               conditions);
    }
#else
    (void)conditions;
#endif
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> NetDiagnostics::TryFailPath(StringView target) noexcept {
    NetSimulationConditions conditions;
    conditions.blocked = true;
    return TrySetConnectionSimulation(target, conditions);
}

Result<void> NetDiagnostics::TryRebind(StringView endpointName) noexcept {
    auto found = TryResolve(endpointName, false);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    return found.Value().entry->endpoint->TryRebind();
}

Result<NetOverlay> NetDiagnostics::TryMakeOverlay(StringView target) const noexcept {
    const NetConnection* connection = nullptr;
    uint64 nowNs = 0;
    if (!target.IsEmpty()) {
        auto found = TryResolve(target, true);
        if (!found) {
            return Result<NetOverlay>::Failure(found.Error());
        }

        connection = found.Value().connection;
        nowNs = found.Value().entry->endpoint->NowNs();
    }

    for (usize index = 0; target.IsEmpty() && connection == nullptr && index < entries_.Size();
         ++index) {
        NetEndpoint& endpoint = *entries_[index]->endpoint;
        nowNs = endpoint.NowNs();
        endpoint.ForEachConnection([&](const NetConnection& candidate) noexcept {
            if (connection == nullptr && candidate.State() == NetConnectionState::Open) {
                connection = &candidate;
            }
        });
    }

    if (connection == nullptr) {
        return Result<NetOverlay>::Failure(ErrorCode::NotFound);
    }

    NetOverlay overlay;
    overlay.rttMs =
        connection->Rtt().HasSample() ? Milliseconds(connection->Rtt().SmoothedNs()) : 0.0;
    overlay.lossPercent = connection->LossPercent(nowNs);
    overlay.sentKilobitsPerSecond = Kilobits(connection->SentBytesPerSecond(nowNs));
    overlay.receivedKilobitsPerSecond = Kilobits(connection->ReceivedBytesPerSecond(nowNs));
    overlay.sendLimitKilobitsPerSecond = Kilobits(connection->SendRate());
    overlay.path = connection->PathKind();
    overlay.isUnstable = connection->IsUnstable();
    overlay.isSendLimited = connection->IsSendLimited();
    return Result<NetOverlay>::Success(overlay);
}

const NetDiagnostics::Entry* NetDiagnostics::FindEntry(const NetEndpoint& endpoint) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->endpoint == &endpoint) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<NetDiagnostics::Target> NetDiagnostics::TryResolve(StringView text,
                                                          bool connectionRequired) const noexcept {
    const usize colon = text.Find(":", StringComparison::CaseSensitive);
    StringView endpointName = colon == IndexNone ? text : text.SliceBytes(0, colon);
    StringView connectionText = colon == IndexNone
                                    ? StringView()
                                    : text.SliceBytes(colon + 1, text.ByteCount() - colon - 1);
    uint32 id = 0;
    if (colon == IndexNone && ParseConnectionId(text, id)) {
        connectionText = text;
        endpointName = StringView();
    } else if (!connectionText.IsEmpty() && !ParseConnectionId(connectionText, id)) {
        return Result<Target>::Failure(ErrorCode::NotFound);
    }

    if (connectionText.IsEmpty() && connectionRequired) {
        return Result<Target>::Failure(ErrorCode::NotFound);
    }

    const auto matches = [endpointName](const Entry& entry) noexcept {
        return endpointName.IsEmpty() || entry.name.View() == endpointName;
    };
    // 살아 있는 것이 먼저다. 다른 끝점의 끝난 연결이 같은 번호로 가리지 않게 한다.
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!matches(*entry)) {
            continue;
        }

        Target target;
        target.entry = entry.Get();
        target.connection =
            connectionText.IsEmpty() ? nullptr : entry->endpoint->FindConnection(id);
        if (connectionText.IsEmpty() || target.connection != nullptr) {
            return Result<Target>::Success(target);
        }
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (!matches(*entry)) {
            continue;
        }

        Target target;
        target.entry = entry.Get();
        for (uint32 age = 0; target.closed == nullptr; ++age) {
            const NetClosedConnection* closed = entry->endpoint->ClosedConnection(age);
            if (closed == nullptr) {
                break;
            }

            target.closed = closed->id == id ? closed : nullptr;
        }

        if (target.closed != nullptr) {
            return Result<Target>::Success(target);
        }
    }

    return Result<Target>::Failure(ErrorCode::NotFound);
}

Result<void> NetDiagnostics::DescribeConnections(StringBuilderBase& out) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        NetEndpoint& endpoint = *entry->endpoint;
        const uint64 nowNs = endpoint.NowNs();
        if (auto written = out.TryAppendFormat(
                "{} on {}: {} connections, {} handshakes pending\n", entry->name.View(),
                endpoint.LocalAddress(), endpoint.ConnectionCount(), endpoint.HalfOpenCount());
            !written) {
            return written;
        }

        Result<void> outcome = Result<void>::Success();
        endpoint.ForEachConnection([&](const NetConnection& connection) noexcept {
            if (!outcome) {
                return;
            }

            const NetStatBlock& stats = connection.Stats();
            outcome = out.TryAppendFormat(
                "  #{} {} {} {} rtt {:.1f} ms loss {:.1f}% out {:.0f}/{:.0f} kbps in {:.0f} kbps "
                "sent {} "
                "({} B) recv {} ({} B){}{}\n",
                connection.Id(), connection.RemoteAddress(), StateName(connection.State()),
                NetPathKindName(connection.PathKind()),
                connection.Rtt().HasSample() ? Milliseconds(connection.Rtt().SmoothedNs()) : 0.0,
                connection.LossPercent(nowNs), Kilobits(connection.SentBytesPerSecond(nowNs)),
                Kilobits(connection.SendRate()), Kilobits(connection.ReceivedBytesPerSecond(nowNs)),
                stats.Total(StatPacketSent), stats.Total(StatPacketSentBytes),
                stats.Total(StatPacketRecv), stats.Total(StatPacketRecvBytes),
                connection.IsUnstable() ? " unstable" : "",
                connection.IsSendLimited() ? " send_limited" : "");
        });
        if (!outcome) {
            return outcome;
        }
    }

    return Result<void>::Success();
}

Result<void> NetDiagnostics::DescribeConnection(StringBuilderBase& out,
                                                StringView target) const noexcept {
    auto found = TryResolve(target, true);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const StringView name = found.Value().entry->name.View();
    if (const NetClosedConnection* closed = found.Value().closed) {
        if (auto written = out.TryAppendFormat(
                "{}:{} {} closed after {:.1f} s: {} by {}\n  sent {} ({} B) recv {} ({} B) lost {} "
                "rtt {:.1f} ms\n",
                name, closed->id, closed->address,
                static_cast<double>(closed->endNs - closed->startNs) /
                    DiagnosticsNanosecondsPerSecond,
                NetCloseReasonName(closed->reason), closed->closedByPeer ? "peer" : "local",
                closed->sentPackets, closed->sentBytes, closed->receivedPackets,
                closed->receivedBytes, closed->lostPackets, closed->rttMs);
            !written) {
            return written;
        }

        return AppendEvents(out, closed->events, closed->startNs);
    }

    const NetConnection& connection = *found.Value().connection;
    const uint64 nowNs = found.Value().entry->endpoint->NowNs();
    const NetStatBlock& stats = connection.Stats();
    const NetRttEstimator& rtt = connection.Rtt();
    if (auto written = out.TryAppendFormat(
            "{}:{} {} {} {} for {:.1f} s\n  rtt {:.1f} ms +- {:.1f} min {:.1f}, loss {:.1f}% (10 s "
            "{:.1f}%), last receive {:.0f} ms ago\n",
            name, connection.Id(), connection.RemoteAddress(), StateName(connection.State()),
            NetPathKindName(connection.PathKind()),
            static_cast<double>(nowNs - connection.StartNs()) / DiagnosticsNanosecondsPerSecond,
            Milliseconds(rtt.SmoothedNs()), Milliseconds(rtt.VariationNs()),
            Milliseconds(rtt.MinimumNs()), stats.Value(StatConnLossPct),
            stats.Value(StatConnLossLongPct),
            Milliseconds(nowNs > connection.LastReceiveNs() ? nowNs - connection.LastReceiveNs()
                                                            : 0));
        !written) {
        return written;
    }

    if (auto written = out.TryAppendFormat(
            "  sent {} ({} B) recv {} ({} B) lost {} late {} duplicate {} violations {} capture {} "
            "packets\n",
            stats.Total(StatPacketSent), stats.Total(StatPacketSentBytes),
            stats.Total(StatPacketRecv), stats.Total(StatPacketRecvBytes),
            stats.Total(StatPacketLost), stats.Total(StatPacketLate),
            stats.Total(StatPacketDuplicate), stats.Total(StatConnViolations),
            connection.Capture().Count());
        !written) {
        return written;
    }

    const NetReliableChannel& messages = connection.Messages();
    if (auto written = out.TryAppendFormat(
            "  send rate {} B/s of {}, exhausted {} passes; messages queued {} B, fragments sent "
            "{} "
            "resent {}, delivered {}, waiting for order {}\n",
            connection.SendRate(), connection.MaxSendRate(), stats.Total(StatBudgetExhaustedTicks),
            messages.QueuedBytes(), stats.Total(StatReliableSent), stats.Total(StatReliableResent),
            stats.Total(StatReliableDelivered), messages.HeldCount());
        !written) {
        return written;
    }

    return AppendEvents(out, connection.Events(), connection.StartNs());
}

Result<void> NetDiagnostics::DescribeStats(StringBuilderBase& out, StringView area) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        NetStatPublisher& publisher = entry->endpoint->Stats();
        if (auto written = out.TryAppendFormat("{}\n", entry->name.View()); !written) {
            return written;
        }

        for (uint32 index = 0; index < NetStatRegistry::Count(); ++index) {
            const NetStat& stat = NetStatRegistry::At(index);
            if (!HasAreaPrefix(stat.Name(), area)) {
                continue;
            }

            const NetStatReading reading = publisher.Read(stat);
            Result<void> written = Result<void>::Success();
            switch (stat.Kind()) {
            case NetStatKind::Counter:
                if (const uint64 total = publisher.Total(stat); total != 0) {
                    written = out.TryAppendFormat("  {} {} ({:.1f}/s)\n", stat.Name(), total,
                                                  reading.value);
                }

                break;
            case NetStatKind::Gauge:
                if (reading.instances != 0) {
                    written = out.TryAppendFormat("  {} median {:.2f} p95 {:.2f} max {:.2f}\n",
                                                  stat.Name(), reading.value, reading.high,
                                                  reading.maximum);
                }

                break;
            case NetStatKind::Histogram:
                if (reading.total != 0) {
                    written =
                        out.TryAppendFormat("  {} count {} median {:.2f} p95 {:.2f}\n", stat.Name(),
                                            reading.total, reading.value, reading.high);
                }

                break;
            }

            if (!written) {
                return written;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> NetDiagnostics::DescribeSimulation(StringBuilderBase& out) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (auto written = out.TryAppendFormat("{}: ", entry->name.View()); !written) {
            return written;
        }

#if ROCKS_WITH_NET_SIMULATION
        if (NetConditionSimulator* simulator = entry->endpoint->Simulator()) {
            if (auto written = AppendConditions(out, simulator->Conditions()); !written) {
                return written;
            }

            continue;
        }
#endif
        if (auto written = out.TryAppend("not available in this build\n"); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

void NetDiagnostics::ResetStats() noexcept {
    for (UniquePtr<Entry>& entry : entries_) {
        entry->endpoint->Stats().Reset();
    }
}

void NetDiagnostics::BeginFile(NetCaptureWriter& writer) const noexcept {
    char build[BuildFingerprint::HexBytes + 1];
    build::ToolBuildId().ToHex(build);
    NetCaptureInfo info;
    info.tickRate = tickRate_;
    info.buildId = StringView(build, BuildFingerprint::HexBytes);
    writer.Begin(info);
}

Result<String> NetDiagnostics::TryDumpCapture(StringView target) noexcept {
    auto found = TryResolve(target, true);
    if (!found) {
        return Result<String>::Failure(found.Error());
    }

    // 끝난 연결의 ring은 이미 없다.
    if (found.Value().connection == nullptr) {
        return Result<String>::Failure(ErrorCode::NotFound);
    }

    const NetConnection& connection = *found.Value().connection;
    NetCaptureWriter writer;
    BeginFile(writer);
    AddConnectionTo(writer, connection, found.Value().entry->endpoint->MasksAddresses());
    for (uint32 index = 0; index < connection.Capture().Count(); ++index) {
        writer.AddPacket(connection.Capture().At(index));
    }

    AddEventsTo(writer, connection);
    StringBuilder<> label(NetAllocator());
    if (auto named =
            label.TryAppendFormat("{}-{}", found.Value().entry->name.View(), connection.Id());
        !named) {
        return Result<String>::Failure(named.Error());
    }

    return TryWriteFile(writer, label.View());
}

Result<String> NetDiagnostics::TryWriteFile(NetCaptureWriter& writer, StringView label) noexcept {
    auto bytes = writer.TryFinish();
    if (!bytes) {
        return Result<String>::Failure(bytes.Error());
    }

    const DateTime now = DateTime::UtcNow();
    int32 year = 0;
    int32 month = 0;
    int32 day = 0;
    now.GetDate(year, month, day);
    // 같은 초에 여럿을 써도 겹치지 않게 순번을 붙인다.
    StringBuilder<> path(NetAllocator());
    if (auto named = path.TryAppendFormat("{}/{:04}{:02}{:02}-{:02}{:02}{:02}-{:03}-{}-{}.rnetcap",
                                          captureDirectory_.View(), year, month, day, now.Hour(),
                                          now.Minute(), now.Second(), now.Millisecond(),
                                          ++fileCount_, label);
        !named) {
        return Result<String>::Failure(named.Error());
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    if (const auto made = platform::MakeDirectoryTree(files, captureDirectory_.View().Data(),
                                                      captureDirectory_.View().ByteCount());
        !made) {
        return Result<String>::Failure(FileErrorCode(made));
    }

    platform::File file;
    if (const auto opened = file.Open(files, path.View().Data(), path.View().ByteCount(),
                                      platform::FileOpenMode::CreateAlways);
        !opened) {
        return Result<String>::Failure(FileErrorCode(opened));
    }

    if (const auto written = file.WriteAll(bytes.Value().Data(), bytes.Value().Size());
        !written.status) {
        return Result<String>::Failure(FileErrorCode(written.status));
    }

    if (const auto closed = file.Close(); !closed) {
        return Result<String>::Failure(FileErrorCode(closed));
    }

    String result(NetAllocator());
    if (auto copied = result.TryAssign(path.View()); !copied) {
        return Result<String>::Failure(copied.Error());
    }

    (void)lastCapturePath_.TryAssign(path.View());
    Log::Info(LogNet, "Wrote packet capture {Path} ({Bytes} bytes)", path.View(),
              bytes.Value().Size());
    return Result<String>::Success(Move(result));
}

Result<void> NetDiagnostics::TryStartCapture(StringView target) noexcept {
    if (!ROCKS_WITH_NET_CAPTURE) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (session_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto found = TryResolve(target, false);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value().closed != nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto session = UniquePtr<Session>::TryMake(NetAllocator());
    if (!session) {
        return Result<void>::Failure(session.Error());
    }

    session.Value()->endpoint = found.Value().entry->endpoint;
    session.Value()->startNs = found.Value().entry->endpoint->NowNs();
    if (found.Value().connection != nullptr) {
        session.Value()->connection = found.Value().connection->Id();
    }

    if (auto named = session.Value()->label.TryAssign(found.Value().entry->name.View()); !named) {
        return named;
    }

    BeginFile(session.Value()->writer);
    session_ = Move(session.Value());
    // 지금 ring에 든 것은 건너뛰고 이제부터 모은다.
    session_->endpoint->ForEachConnection(
        [this](NetConnection& connection) noexcept { CollectConnection(connection); });
    return Result<void>::Success();
}

void NetDiagnostics::CollectConnection(NetConnection& connection) noexcept {
    if (session_->connection != 0 && session_->connection != connection.Id()) {
        return;
    }

    NetCaptureRing& ring = connection.Capture();
    Session::Progress* progress = nullptr;
    for (Session::Progress& known : session_->progress) {
        progress = known.connection == connection.Id() ? &known : progress;
    }

    if (progress == nullptr) {
        Session::Progress added;
        added.connection = connection.Id();
        if (!ring.IsEnabled()) {
            ring.SetCapacity(SessionRingBytes);
            added.enabledRing = true;
        }

        // 캡처를 켠 뒤에 생긴 연결은 ring에 남은 처음 것부터 담는다. ring이 꺼진 끝점이면 연결이
        // 생긴 tick의 패킷은 빠진다(여기서야 켠다).
        added.next = connection.StartNs() >= session_->startNs ? 0 : ring.TotalCount();
        if (!session_->progress.TryPushBack(added)) {
            return;
        }

        progress = &session_->progress.Last();
        const Entry* entry = FindEntry(*session_->endpoint);
        AddConnectionTo(session_->writer, connection,
                        entry == nullptr || entry->endpoint->MasksAddresses());
    }

    const uint64 total = ring.TotalCount();
    const uint64 oldest = total - ring.Count();
    session_->missedPackets += oldest > progress->next ? oldest - progress->next : 0;
    for (uint64 number = progress->next > oldest ? progress->next : oldest; number < total;
         ++number) {
        session_->writer.AddPacket(ring.At(static_cast<uint32>(number - oldest)));
    }

    progress->next = total;
}

void NetDiagnostics::CollectPackets() noexcept {
    session_->endpoint->ForEachConnection(
        [this](NetConnection& connection) noexcept { CollectConnection(connection); });
}

Result<String> NetDiagnostics::TryStopCapture() noexcept {
    if (!session_) {
        return Result<String>::Failure(ErrorCode::NotFound);
    }

    CollectPackets();
    UniquePtr<Session> session = Move(session_);
    if (session->missedPackets != 0) {
        Log::Warning(LogNet,
                     "Continuous capture missed {Count} packets, raise net.capture.ring_bytes",
                     session->missedPackets);
    }

    session->endpoint->ForEachConnection([&](NetConnection& connection) noexcept {
        for (const Session::Progress& progress : session->progress) {
            if (progress.connection != connection.Id()) {
                continue;
            }

            AddEventsTo(session->writer, connection);
            if (progress.enabledRing) {
                connection.Capture().SetCapacity(0);
            }
        }
    });
    return TryWriteFile(session->writer, session->label.View());
}

bool NetDiagnostics::AdmitDump(uint64 nowNs) noexcept {
    if (dumpCount_ == 0 || nowNs >= dumpWindowNs_ + DiagnosticsNanosecondsPerMinute) {
        dumpWindowNs_ = nowNs;
        dumpCount_ = 0;
    }

    if (dumpCount_ >= maxDumpsPerMinute_) {
        return false;
    }

    ++dumpCount_;
    return true;
}

void NetDiagnostics::OnConnectionClosed(NetEndpoint& endpoint, NetConnection& connection) noexcept {
    if (session_ && session_->endpoint == &endpoint) {
        CollectConnection(connection);
        for (const Session::Progress& progress : session_->progress) {
            if (progress.connection == connection.Id()) {
                // 같은 연결을 다시 적으면 읽는 쪽은 뒤의 것(종료 사유가 있는 것)을 쓴다.
                AddConnectionTo(session_->writer, connection, endpoint.MasksAddresses());
                AddEventsTo(session_->writer, connection);
            }
        }
    }

    if (!IsAbnormalClose(connection.CloseReason()) || connection.Capture().Count() == 0 ||
        !AdmitDump(endpoint.NowNs())) {
        return;
    }

    const Entry* entry = FindEntry(endpoint);
    NetCaptureWriter writer;
    BeginFile(writer);
    AddConnectionTo(writer, connection, endpoint.MasksAddresses());
    for (uint32 index = 0; index < connection.Capture().Count(); ++index) {
        writer.AddPacket(connection.Capture().At(index));
    }

    AddEventsTo(writer, connection);
    StringBuilder<> label(NetAllocator());
    (void)label.TryAppendFormat("{}-{}-{}", entry != nullptr ? entry->name.View() : "endpoint",
                                connection.Id(), NetCloseReasonName(connection.CloseReason()));
    if (auto written = TryWriteFile(writer, label.View()); !written) {
        Log::Warning(LogNet, "Writing the capture of connection {Id} failed: {Error}",
                     connection.Id(), ErrorCodeName(written.Error()));
    }
}

} // namespace rocks::net
