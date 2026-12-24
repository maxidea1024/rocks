#pragma once

#include <Config/ConfigContext.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>
#include <World/World.h>

namespace rocks::navigation {

// World에 등록된 물리 설정이다(없으면 fallback). navmesh 입력 형상은 이 설정으로 모은다.
inline const PhysicsSettings& PhysicsOf(World& world, const PhysicsSettings& fallback) noexcept {
    config::ConfigContext* context = world.Settings();
    if (context == nullptr) {
        return fallback;
    }

    const auto* registered = static_cast<const PhysicsSettings*>(
        context->FindSettings(GeneratedType<PhysicsSettings>::Id()));
    return registered != nullptr ? *registered : fallback;
}

} // namespace rocks::navigation
