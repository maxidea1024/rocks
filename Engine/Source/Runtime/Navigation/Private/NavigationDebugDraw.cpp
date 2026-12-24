// World 내비게이션 시스템의 디버그 표시(Docs/Design/Navigation 9.5절 NV8a).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDebugConfig.h"
#include "NavDebugDraw.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>

namespace rocks {

void NavigationWorldSubsystem::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    if (world_ == nullptr) {
        return;
    }

    const navigation::NavDebugConfig config = navigation::ReadNavDebugConfig(*world_);
    if (!config.enabled) {
        return;
    }

    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        if (config.agent != navigation::NavDrawAllAgents &&
            static_cast<usize>(config.agent) != agent) {
            continue;
        }

        Result<void> drawn =
            navigation::DrawNavMesh(navMeshes_[agent], config.options, view.location, out);
        if (!drawn && !debugDrawFailureLogged_) {
            debugDrawFailureLogged_ = true;
            Log::Warning(navigation::LogNavigation,
                         "Navmesh of supported agent {Index} could not be drawn ({Error}; reported "
                         "once per world)",
                         agent, ErrorCodeName(drawn.Error()));
        }
    }
}

} // namespace rocks
