#pragma once

#include <NetDiagnostics/NetMetricsDocument.h>
#include <NetReplication/NetLevelRoster.h>

namespace rocks::net {

// net.levels.file에 쓰는 레벨 명단이다(Docs/Design/GameNetworking 7.58절).
class NetLevelsDocument final : public NetMetricsDocument {
public:
    Result<void> Write(StringBuilderBase& out) const noexcept override {
        return WriteNetLevelRoster(roster, out);
    }

    NetLevelRoster roster;
};

} // namespace rocks::net
