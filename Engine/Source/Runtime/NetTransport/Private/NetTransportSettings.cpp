#include <NetTransport/NetTransportSettings.h>

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <NetBase/NetTime.h>

namespace rocks::net {

// 이름은 콘솔에 쓰는 것과 같다.
constexpr Span<const cvar::EnumEntry> CVarEnumNames(NetSimulationPreset) noexcept {
    static constexpr cvar::EnumEntry Entries[] = {
        {"None", static_cast<int32>(NetSimulationPreset::None)},
        {"Good", static_cast<int32>(NetSimulationPreset::Good)},
        {"Average", static_cast<int32>(NetSimulationPreset::Average)},
        {"Poor", static_cast<int32>(NetSimulationPreset::Poor)},
        {"Mobile", static_cast<int32>(NetSimulationPreset::Mobile)},
        {"Terrible", static_cast<int32>(NetSimulationPreset::Terrible)},
    };
    return Entries;
}

constexpr Span<const cvar::EnumEntry> CVarEnumNames(NetSimulationDirection) noexcept {
    static constexpr cvar::EnumEntry Entries[] = {
        {"Both", static_cast<int32>(NetSimulationDirection::Both)},
        {"In", static_cast<int32>(NetSimulationDirection::Incoming)},
        {"Out", static_cast<int32>(NetSimulationDirection::Outgoing)},
    };
    return Entries;
}

namespace {

constexpr int32 SettingBytesPerKibibyte = 1024;

// 배포 빌드의 기본값은 주소를 가리고 캡처를 끈다.
constexpr bool DefaultMaskAddresses = ROCKS_BUILD_RELEASE != 0;
constexpr bool DefaultCaptureNotes = ROCKS_BUILD_RELEASE == 0;
constexpr int32 DefaultCaptureBytes = ROCKS_BUILD_RELEASE != 0 ? 0 : 256 * 1024;

constinit CVar<int32> KeepAliveVar =
    cvar::Var("net.conn.keep_alive", 250)
        .Help("Milliseconds without sending after which a connection sends a keep-alive. Applies "
              "to endpoints created afterwards.")
        .Range(10, 10'000)
        .Clamp();
constinit CVar<float> TimeoutVar =
    cvar::Var("net.conn.timeout", 10.0F)
        .Help("Seconds without receiving after which a connection closes. 0 never closes (for "
              "debugging a stopped process).")
        .Range(0.0F, 3600.0F)
        .Clamp();
constinit CVar<float> HandshakeTimeoutVar =
    cvar::Var("net.conn.handshake_timeout", 5.0F)
        .Help("Seconds a client retries the handshake, and a server remembers one.")
        .Range(0.5F, 60.0F)
        .Clamp();
constinit CVar<float> UnstableAfterVar =
    cvar::Var("net.conn.unstable_after", 1.0F)
        .Help("Seconds without receiving after which a connection is reported as unstable.")
        .Range(0.1F, 60.0F)
        .Clamp();
constinit CVar<float> StallLimitVar =
    cvar::Var("net.conn.stall_limit", 60.0F)
        .Help("Seconds a stalled server keeps its clients connected from its receive thread. 0 "
              "sends nothing during a stall. Applies to endpoints created afterwards.")
        .Range(0.0F, 3600.0F)
        .Clamp();
constinit CVar<int32> ReceiveQueueVar =
    cvar::Var("net.conn.recv_queue", 256)
        .Help("Packets one connection may queue between two receive passes.")
        .Range(8, 4096)
        .Clamp();
constinit CVar<int32> MaxReceivePacketsVar =
    cvar::Var("net.conn.max_recv_packets", 240)
        .Help("Packets per second a server accepts from one client.")
        .Range(1, 100'000)
        .Clamp();
constinit CVar<int32> MaxReceiveBytesVar =
    cvar::Var("net.conn.max_recv_bytes", 64'000)
        .Help("Bytes per second a server accepts from one client.")
        .Range(1200, 100'000'000)
        .Clamp();
constinit CVar<int32> MaxViolationsVar =
    cvar::Var("net.conn.max_violations", 8)
        .Help("Protocol violations within ten seconds that a connection survives.")
        .Range(0, 10'000)
        .Clamp();
constinit CVar<int32> MaxSendPacketsVar =
    cvar::Var("net.send.max_packets", 4)
        .Help("Packets one connection may send per send pass.")
        .Range(1, 64)
        .Clamp();

constinit CVar<int32> ReliableMaxMessageVar = cvar::Var("net.reliable.max_message", 256)
                                                  .Help("Largest reliable message to send, in KiB.")
                                                  .Range(1, 256)
                                                  .Clamp();
constinit CVar<int32> ReliableMaxQueuedVar =
    cvar::Var("net.reliable.max_queued", 1024)
        .Help("KiB of reliable messages one connection may hold before it closes with "
              "reliable_overflow. At least twice net.reliable.max_message is used.")
        .Range(16, 65'536)
        .Clamp();
constinit CVar<int32> ReliableShareVar =
    cvar::Var("net.reliable.tick_share", 50)
        .Help("Percentage of the send budget reliable messages may use while other content waits. "
              "Above 50 it has no more effect while objects too large to share a packet wait too.")
        .Range(1, 100)
        .Clamp();
constinit CVar<int32> RateMaxVar =
    cvar::Var("net.rate.max", 64'000)
        .Help("Bytes per second a server sends to one client at most.")
        .Range(1'000, 100'000'000)
        .Clamp();
constinit CVar<int32> RateMinVar =
    cvar::Var("net.rate.min", 8'000)
        .Help("Bytes per second a connection may always send, however bad the network is.")
        .Range(1'000, 100'000'000)
        .Clamp();
constinit CVar<int32> RateClientMaxVar = cvar::Var("net.rate.client_max", 16'000)
                                             .Help("Bytes per second a client sends at most.")
                                             .Range(1'000, 100'000'000)
                                             .Clamp();
constinit CVar<int32> RateIntervalVar =
    cvar::Var("net.rate.eval_interval", 500)
        .Help("Milliseconds between two adjustments of the send rate.")
        .Range(50, 10'000)
        .Clamp();

constinit CVar<int32> MaxHalfOpenVar = cvar::Var("net.handshake.max_half_open", 1024)
                                           .Help("Handshakes a server remembers at once.")
                                           .Range(1, 65'536)
                                           .Clamp();
constinit CVar<int32> HandshakesPerSecondVar =
    cvar::Var("net.handshake.max_per_second", 2000)
        .Help("Key agreements per second a server performs for new connections.")
        .Range(1, 1'000'000)
        .Clamp();
constinit CVar<int32> CookieThresholdVar =
    cvar::Var("net.handshake.cookie_threshold", 256)
        .Help("Unfinished handshakes from which on a server asks everyone for a cookie.")
        .Range(0, 65'536)
        .Clamp();
constinit CVar<int32> CookieRateVar =
    cvar::Var("net.handshake.cookie_rate", 200)
        .Help("Handshake datagrams per second from which on a server asks everyone for a cookie.")
        .Range(0, 1'000'000)
        .Clamp();
constinit CVar<int32> PrefixRateVar =
    cvar::Var("net.handshake.prefix_rate", 20)
        .Help("Handshakes per second one address prefix may start (IPv4 /32, IPv6 /64).")
        .Range(1, 100'000)
        .Clamp();
constinit CVar<int32> PrefixBurstVar = cvar::Var("net.handshake.prefix_burst", 40)
                                           .Help("Handshakes one address prefix may start at once.")
                                           .Range(1, 100'000)
                                           .Clamp();

constinit CVar<bool> ReceiveInlineVar =
    cvar::Var("net.recv.inline", false)
        .Help("A server reads its socket in the receive pass instead of on a thread of its own. "
              "Applies to endpoints created afterwards.");
constinit CVar<int32> ReceiveLaneQueueVar =
    cvar::Var("net.recv.queue", 4096)
        .Help("Datagrams the receive thread of a server may queue between two receive passes. "
              "Rounded up to a power of two.")
        .Range(256, 65'536)
        .Clamp();
constinit CVar<int32> SocketReceiveBufferVar =
    cvar::Var("net.socket.recv_buffer", 0)
        .Help("Socket receive buffer in KiB. 0 uses 4096 for servers and 512 for clients.")
        .Range(0, 65'536)
        .Clamp();
constinit CVar<int32> SocketSendBufferVar =
    cvar::Var("net.socket.send_buffer", 0)
        .Help("Socket send buffer in KiB. 0 uses 4096 for servers and 512 for clients.")
        .Range(0, 65'536)
        .Clamp();

constinit CVar<int32> CaptureRingBytesVar =
    cvar::Var("net.capture.ring_bytes", DefaultCaptureBytes)
        .Help("Bytes of recent plain packets, with their notes and index, kept per connection for "
              "captures. 0 turns the ring off.")
        .Range(0, 64 * 1024 * 1024)
        .Clamp();
constinit CVar<bool> CaptureNotesVar =
    cvar::Var("net.capture.notes", DefaultCaptureNotes)
        .Help("Record which object, field and RPC each sent bit belongs to next to the captured "
              "packets.");
constinit CVar<int32> StatsDetailVar =
    cvar::Var("net.stats.detail", 1)
        .Help("Statistics tier that is counted: 0 always-on values, 1 per frame kind and "
              "histograms, 2 on request.")
        .Range(0, 2)
        .Clamp();
constinit CVar<float> StatsIntervalVar = cvar::Var("net.stats.interval", 1.0F)
                                             .Help("Seconds between two statistics publications.")
                                             .Range(0.1F, 60.0F)
                                             .Clamp();
constinit CVar<bool> MaskAddressVar =
    cvar::Var("net.log.mask_address", DefaultMaskAddresses)
        .Help("Hide the last part of remote addresses in logs and captures.");

constinit CVar<NetSimulationPreset> SimulationPresetVar =
    cvar::Var("net.sim.preset", NetSimulationPreset::None)
        .Help("Network condition preset the other net.sim values start from.")
        .Cheat();
constinit CVar<NetSimulationDirection> SimulationDirectionVar =
    cvar::Var("net.sim.direction", NetSimulationDirection::Both)
        .Help("Direction the simulated conditions apply to.")
        .Cheat();
constinit CVar<float> SimulationLossVar = cvar::Var("net.sim.loss", 0.0F)
                                              .Help("Simulated packet loss in percent.")
                                              .Range(0.0F, 100.0F)
                                              .Clamp()
                                              .Cheat();
constinit CVar<float> SimulationLossBurstVar =
    cvar::Var("net.sim.loss_burst", 0.0F)
        .Help("Average run length of simulated losses. 0 keeps the preset, 1 or less makes losses "
              "independent.")
        .Range(0.0F, 1000.0F)
        .Clamp()
        .Cheat();
constinit CVar<float> SimulationDelayVar = cvar::Var("net.sim.delay", 0.0F)
                                               .Help("Simulated one-way delay in milliseconds.")
                                               .Range(0.0F, 3'600'000.0F)
                                               .Clamp()
                                               .Cheat();
constinit CVar<float> SimulationJitterVar =
    cvar::Var("net.sim.jitter", 0.0F)
        .Help("Simulated variation of the delay in milliseconds.")
        .Range(0.0F, 3'600'000.0F)
        .Clamp()
        .Cheat();
constinit CVar<float> SimulationReorderVar = cvar::Var("net.sim.reorder", 0.0F)
                                                 .Help("Simulated reordering in percent.")
                                                 .Range(0.0F, 100.0F)
                                                 .Clamp()
                                                 .Cheat();
constinit CVar<float> SimulationDuplicateVar = cvar::Var("net.sim.duplicate", 0.0F)
                                                   .Help("Simulated duplication in percent.")
                                                   .Range(0.0F, 100.0F)
                                                   .Clamp()
                                                   .Cheat();
constinit CVar<float> SimulationCorruptVar =
    cvar::Var("net.sim.corrupt", 0.0F)
        .Help("Percentage of packets with one flipped bit.")
        .Range(0.0F, 100.0F)
        .Clamp()
        .Cheat();
constinit CVar<int32> SimulationRateLimitVar =
    cvar::Var("net.sim.rate_limit", 0)
        .Help("Simulated bandwidth limit in bytes per second. 0 is unlimited.")
        .Range(0, 1'000'000'000)
        .Clamp()
        .Cheat();
constinit CVar<int32> SimulationSeedVar =
    cvar::Var("net.sim.seed", 1).Help("Seed of the simulated conditions.").Cheat();

void OverrideWith(float& target, float value) noexcept {
    target = value > 0.0F ? value : target;
}

} // namespace

Result<void> RegisterNetTransportSettings(config::ConfigContext& context) noexcept {
    if (auto registered = context.Register(
            KeepAliveVar, TimeoutVar, HandshakeTimeoutVar, UnstableAfterVar, StallLimitVar,
            ReceiveQueueVar, MaxReceivePacketsVar, MaxReceiveBytesVar, MaxViolationsVar,
            MaxSendPacketsVar, MaxHalfOpenVar, HandshakesPerSecondVar, CookieThresholdVar,
            CookieRateVar, PrefixRateVar, PrefixBurstVar);
        !registered) {
        return registered;
    }

    if (auto registered =
            context.Register(ReliableMaxMessageVar, ReliableMaxQueuedVar, ReliableShareVar,
                             RateMaxVar, RateMinVar, RateClientMaxVar, RateIntervalVar);
        !registered) {
        return registered;
    }

    return context.Register(
        ReceiveInlineVar, ReceiveLaneQueueVar, SocketReceiveBufferVar, SocketSendBufferVar,
        CaptureRingBytesVar, CaptureNotesVar, StatsDetailVar, StatsIntervalVar, MaskAddressVar,
        SimulationPresetVar, SimulationDirectionVar, SimulationLossVar, SimulationLossBurstVar,
        SimulationDelayVar, SimulationJitterVar, SimulationReorderVar, SimulationDuplicateVar,
        SimulationCorruptVar, SimulationRateLimitVar, SimulationSeedVar);
}

void ApplyNetTransportSettings(NetEndpointDesc& desc) noexcept {
    const bool isServer = !desc.serverKey.IsEmpty();
    NetConnectionSettings& connection = desc.connection;
    connection.keepAliveMs = static_cast<uint32>(KeepAliveVar.Get());
    connection.timeoutMs = NetSecondsToMs(TimeoutVar.Get());
    connection.handshakeTimeoutMs = NetSecondsToMs(HandshakeTimeoutVar.Get());
    connection.unstableAfterMs = NetSecondsToMs(UnstableAfterVar.Get());
    connection.receiveQueueCapacity = static_cast<uint32>(ReceiveQueueVar.Get());
    connection.maxReceivePackets = static_cast<uint32>(MaxReceivePacketsVar.Get());
    connection.maxReceiveBytes = static_cast<uint32>(MaxReceiveBytesVar.Get());
    connection.maxViolations = static_cast<uint32>(MaxViolationsVar.Get());
    connection.maxPacketsPerSend = static_cast<uint32>(MaxSendPacketsVar.Get());
    connection.captureBytes = NetCaptureRingBytesSetting();
    connection.captureNotes = NetCaptureNotesSetting();
    connection.reliable.maxMessageBytes =
        static_cast<usize>(ReliableMaxMessageVar.Get()) * SettingBytesPerKibibyte;
    connection.reliable.maxQueuedBytes =
        static_cast<usize>(ReliableMaxQueuedVar.Get()) * SettingBytesPerKibibyte;
    // 가장 큰 메시지가 대기열의 절반에 들어가야 한다(NetMessageRoom).
    const usize needed = (connection.reliable.maxMessageBytes + NetReliableMessageCost) * 2;
    if (connection.reliable.maxQueuedBytes < needed) {
        connection.reliable.maxQueuedBytes = needed;
    }

    connection.messageSharePercent = static_cast<uint32>(ReliableShareVar.Get());
    connection.rate.maximum = static_cast<uint32>(RateMaxVar.Get());
    connection.rate.minimum = static_cast<uint32>(RateMinVar.Get());
    connection.rate.intervalMs = static_cast<uint32>(RateIntervalVar.Get());
    connection.clientMaximumRate = static_cast<uint32>(RateClientMaxVar.Get());

    NetHandshakeLimits& handshake = desc.handshake;
    handshake.maxHalfOpen = static_cast<uint32>(MaxHalfOpenVar.Get());
    handshake.maxPerSecond = static_cast<uint32>(HandshakesPerSecondVar.Get());
    handshake.cookieHalfOpen = static_cast<uint32>(CookieThresholdVar.Get());
    handshake.cookieHellosPerSecond = static_cast<uint32>(CookieRateVar.Get());
    handshake.prefixPerSecond = static_cast<uint32>(PrefixRateVar.Get());
    handshake.prefixBurst = static_cast<uint32>(PrefixBurstVar.Get());
    handshake.halfOpenMs = connection.handshakeTimeoutMs;

    desc.receiveMode =
        isServer && !ReceiveInlineVar.Get() ? NetReceiveMode::Lane : NetReceiveMode::Inline;
    desc.receiveQueueCapacity = static_cast<uint32>(ReceiveLaneQueueVar.Get());
    desc.stallLimitMs = NetSecondsToMs(StallLimitVar.Get());
    const uint32 defaultBuffer = isServer ? NetServerSocketBufferBytes : NetClientSocketBufferBytes;
    const int32 receiveKibibytes = SocketReceiveBufferVar.Get();
    const int32 sendKibibytes = SocketSendBufferVar.Get();
    desc.socket.receiveBufferBytes =
        receiveKibibytes != 0 ? static_cast<uint32>(receiveKibibytes * SettingBytesPerKibibyte)
                              : defaultBuffer;
    desc.socket.sendBufferBytes = sendKibibytes != 0
                                      ? static_cast<uint32>(sendKibibytes * SettingBytesPerKibibyte)
                                      : defaultBuffer;
    desc.stats.role = isServer ? NetStatRole::Server : NetStatRole::Client;
    desc.stats.detail = static_cast<uint8>(StatsDetailVar.Get());
    desc.stats.intervalMs = NetSecondsToMs(StatsIntervalVar.Get());
    desc.maskAddresses = MaskAddressVar.Get();
}

NetSimulationConditions NetSimulationSetting() noexcept {
    // 치트 변수라 배포 빌드에서는 늘 기본값이다.
    NetSimulationConditions conditions = NetSimulationPresetConditions(SimulationPresetVar.Get());
    OverrideWith(conditions.lossPercent, SimulationLossVar.Get());
    OverrideWith(conditions.lossBurst, SimulationLossBurstVar.Get());
    OverrideWith(conditions.delayMs, SimulationDelayVar.Get());
    OverrideWith(conditions.jitterMs, SimulationJitterVar.Get());
    OverrideWith(conditions.reorderPercent, SimulationReorderVar.Get());
    OverrideWith(conditions.duplicatePercent, SimulationDuplicateVar.Get());
    OverrideWith(conditions.corruptPercent, SimulationCorruptVar.Get());
    if (const int32 limit = SimulationRateLimitVar.Get(); limit != 0) {
        conditions.rateLimitBytesPerSecond = static_cast<uint32>(limit);
    }

    conditions.direction = SimulationDirectionVar.Get();
    return conditions;
}

uint64 NetSimulationSeedSetting() noexcept {
    return static_cast<uint64>(SimulationSeedVar.Get());
}

bool NetCaptureNotesSetting() noexcept {
    return CaptureNotesVar.Get();
}

usize NetCaptureRingBytesSetting() noexcept {
    return static_cast<usize>(CaptureRingBytesVar.Get());
}

} // namespace rocks::net
