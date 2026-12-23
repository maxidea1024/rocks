#include <NetGame/NetGameSettings.h>

#include "NetGameCommands.h"

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Text/String.h>
#include <NetSession/NetServerBrowser.h>

namespace rocks::net {
namespace {

constinit CVar<int32> ServerPortVar =
    cvar::Var("net.server.port", static_cast<int32>(NetDefaultGamePort))
        .Help("UDP port a server listens on. 0 lets the OS choose. Applies to servers started "
              "afterwards.")
        .Range(0, 65'535)
        .Clamp();
constinit CVar<bool> AllowUnverifiedPlayersVar =
    cvar::Var("net.server.allow_unverified_players", ROCKS_BUILD_RELEASE == 0)
        .Help("Let a server start without an authentication provider. Anyone can then join under "
              "any name.")
        .ConsoleReadOnly();
constinit CVar<String> ServerNameVar =
    cvar::Var("net.server.name", "")
        .Help("Name a server answers status queries with. Applies to servers started afterwards.");
constinit CVar<String> PlayerNameVar =
    cvar::Var("net.player.name", "Player").Help("Name used by net.open and net.connect.");
constinit CVar<String> ConnectVar =
    cvar::Var("net.connect", "")
        .Help("Server to join once the default map is open, such as 127.0.0.1:7777.")
        .ConsoleReadOnly();
constinit CVar<int32> OverlayVar =
    cvar::Var("net.overlay", 0)
        .Help("Network information on the screen: 0 off, 1 one line, 2 connections, 3 details.")
        .Range(0, 3)
        .Clamp();
constinit CVar<bool> TrustAnyKeyVar =
    cvar::Var("net.dev.trust_any_key", ROCKS_BUILD_RELEASE == 0)
        .Help("Connect with the public key the server itself reports when none is known. Open to "
              "a man in the middle; meant for development and LAN play.")
        .ConsoleReadOnly();

} // namespace

Result<void> RegisterNetGameSettings(config::ConfigContext& context) noexcept {
    auto registered = context.Register(ServerPortVar, AllowUnverifiedPlayersVar, TrustAnyKeyVar,
                                       ServerNameVar, PlayerNameVar, ConnectVar, OverlayVar);
    if (!registered) {
        return registered;
    }

    return net_game_detail::RegisterCommands(context);
}

uint16 NetServerPortSetting() noexcept {
    return static_cast<uint16>(ServerPortVar.Get());
}

bool NetAllowUnverifiedPlayersSetting() noexcept {
    return AllowUnverifiedPlayersVar.Get();
}

StringView NetServerNameSetting() noexcept {
    return ServerNameVar.Get();
}

StringView NetPlayerNameSetting() noexcept {
    return PlayerNameVar.Get();
}

StringView NetConnectSetting() noexcept {
    return ConnectVar.Get();
}

uint32 NetOverlaySetting() noexcept {
    return static_cast<uint32>(OverlayVar.Get());
}

bool NetTrustAnyKeySetting() noexcept {
    return TrustAnyKeyVar.Get();
}

} // namespace rocks::net
