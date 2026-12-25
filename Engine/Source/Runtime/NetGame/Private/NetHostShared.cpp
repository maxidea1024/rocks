#include "NetHostShared.h"

#include "NetGameLog.h"

#include <Base/Compiler.h>
#include <NetGame/NetGameSettings.h>

namespace rocks::net {

void NetHostShared::SetRole(config::NetworkRole role) noexcept {
    if (settings != nullptr) {
        if (auto set = settings->SetNetworkRole(role); !set) {
            Log::Warning(LogNetGame, "Cannot change the network role of the settings: {Error}",
                         ErrorCodeName(set.Error()));
        }
    }
}

bool NetHostShared::AllowsUnverifiedPlayers() const noexcept {
    return settings != nullptr ? NetAllowUnverifiedPlayersSetting() : ROCKS_BUILD_RELEASE == 0;
}

bool NetHostShared::TrustsAnyKey() const noexcept {
    return settings != nullptr ? NetTrustAnyKeySetting() : ROCKS_BUILD_RELEASE == 0;
}

NetReplicationSettings NetHostShared::Replication() const noexcept {
    return settings != nullptr ? NetReplicationSetting() : desc.replication;
}

} // namespace rocks::net
