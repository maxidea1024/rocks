#include <NetSession/NetSessionSettings.h>

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <NetBase/NetTime.h>
#include <NetTransport/NetTransportSettings.h>

namespace rocks::net {
namespace {

constexpr int32 SessionMaxPort = 65'535;

constinit CVar<int32> MaxPlayersVar =
    cvar::Var("net.session.max_players", 16)
        .Help("Players a server accepts, including those being verified. Applies to sessions "
              "created afterwards.")
        .Range(1, 10'000)
        .Clamp();
constinit CVar<int32> MaxPendingVar =
    cvar::Var("net.session.max_pending", 64)
        .Help("Connections that may wait without asking to join. The oldest closes first.")
        .Range(1, 10'000)
        .Clamp();
constinit CVar<float> JoinTimeoutVar = cvar::Var("net.session.join_timeout", 5.0F)
                                           .Help("Seconds a new connection has to ask to join.")
                                           .Range(0.1F, 600.0F)
                                           .Clamp();
constinit CVar<float> AuthTimeoutVar =
    cvar::Var("net.session.auth_timeout", 5.0F)
        .Help("Seconds the server waits for the verification of a player.")
        .Range(0.1F, 600.0F)
        .Clamp();
constinit CVar<float> LoadTimeoutVar =
    cvar::Var("net.conn.load_timeout", 60.0F)
        .Help("Seconds without receiving after which a connection closes while the player loads "
              "the world. Values below net.conn.timeout have no effect.")
        .Range(1.0F, 3600.0F)
        .Clamp();

constinit CVar<int32> TickRateVar =
    cvar::Var("net.tick.rate", 60)
        .Help("Simulation ticks per second of a server. Applies to servers started afterwards.")
        .Range(NetMinTickRate, NetMaxTickRate)
        .Clamp();

constinit CVar<bool> StatusQueryVar =
    cvar::Var("net.server.status_query", true)
        .Help("Answer server status queries and be found on the LAN. Applies to sessions created "
              "afterwards.");
constinit CVar<int32> LanPortVar = cvar::Var("net.lan.port", static_cast<int32>(NetDefaultGamePort))
                                       .Help("First port a LAN search asks.")
                                       .Range(1, SessionMaxPort)
                                       .Clamp();
constinit CVar<int32> LanPortCountVar = cvar::Var("net.lan.port_count", 8)
                                            .Help("Number of consecutive ports a LAN search asks.")
                                            .Range(1, 64)
                                            .Clamp();

} // namespace

Result<void> RegisterNetSessionSettings(config::ConfigContext& context) noexcept {
    return context.Register(MaxPlayersVar, MaxPendingVar, JoinTimeoutVar, AuthTimeoutVar,
                            LoadTimeoutVar, TickRateVar, StatusQueryVar, LanPortVar,
                            LanPortCountVar);
}

uint16 NetTickRateSetting() noexcept {
    return static_cast<uint16>(TickRateVar.Get());
}

void ApplyNetSessionSettings(NetSessionServerDesc& desc) noexcept {
    ApplyNetTransportSettings(desc.endpoint);
    desc.tickRate = NetTickRateSetting();
    desc.limits.maxPlayers = static_cast<uint32>(MaxPlayersVar.Get());
    desc.limits.maxPending = static_cast<uint32>(MaxPendingVar.Get());
    desc.limits.joinTimeoutMs = NetSecondsToMs(JoinTimeoutVar.Get());
    desc.limits.authTimeoutMs = NetSecondsToMs(AuthTimeoutVar.Get());
    desc.limits.loadTimeoutMs = NetSecondsToMs(LoadTimeoutVar.Get());
    desc.describeMismatch = ROCKS_BUILD_RELEASE == 0;
    desc.answersStatusQueries = StatusQueryVar.Get();
}

void ApplyNetServerBrowserSettings(NetServerBrowserDesc& desc) noexcept {
    const int32 port = LanPortVar.Get();
    // 범위의 끝이 포트 번호를 넘지 않게 자른다.
    const int32 available = SessionMaxPort - port + 1;
    const int32 count = LanPortCountVar.Get();
    desc.lanPort = static_cast<uint16>(port);
    desc.lanPortCount = static_cast<uint16>(count < available ? count : available);
}

} // namespace rocks::net
