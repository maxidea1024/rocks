#include <NetSession/NetSessionSettings.h>

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <NetTransport/NetTransportSettings.h>

namespace rocks::net {
namespace {

constexpr double SessionNanosecondsPerSecond = 1e9;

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

uint64 ToNanoseconds(float seconds) noexcept {
    return static_cast<uint64>(static_cast<double>(seconds) * SessionNanosecondsPerSecond);
}

} // namespace

Result<void> RegisterNetSessionSettings(config::ConfigContext& context) noexcept {
    return context.Register(MaxPlayersVar, MaxPendingVar, JoinTimeoutVar, AuthTimeoutVar,
                            LoadTimeoutVar);
}

void ApplyNetSessionSettings(NetSessionServerDesc& desc) noexcept {
    ApplyNetTransportSettings(desc.endpoint);
    desc.limits.maxPlayers = static_cast<uint32>(MaxPlayersVar.Get());
    desc.limits.maxPending = static_cast<uint32>(MaxPendingVar.Get());
    desc.limits.joinTimeoutNs = ToNanoseconds(JoinTimeoutVar.Get());
    desc.limits.authTimeoutNs = ToNanoseconds(AuthTimeoutVar.Get());
    desc.limits.loadTimeoutNs = ToNanoseconds(LoadTimeoutVar.Get());
    desc.describeMismatch = ROCKS_BUILD_RELEASE == 0;
}

} // namespace rocks::net
