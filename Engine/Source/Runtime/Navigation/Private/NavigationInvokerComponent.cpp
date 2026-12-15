// navigation invoker 컴포넌트다(UE UNavigationInvokerComponent — Docs/Design/EngineRuntime 42.3절).
#include "NavigationLog.h"

#include <Navigation/NavigationInvokerComponent.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

NavigationInvokerComponent::NavigationInvokerComponent(Allocator& allocator) noexcept
    : Component(allocator) {
}

void NavigationInvokerComponent::SetGenerationRadii(float generationRadius,
                                                    float removalRadius) noexcept {
    tileGenerationRadius = generationRadius;
    tileRemovalRadius = removalRadius;
    // UE는 등록 때 반경을 복사해 다시 켤 때까지 옛 값이다 — 켜져 있으면 다시 등록한다(42.7절 차이
    // 1).
    if (HasWorld() && IsEnabled()) {
        RegisterInvoker();
    }
}

void NavigationInvokerComponent::OnEnable() noexcept {
    RegisterInvoker();
}

void NavigationInvokerComponent::OnDisable() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<NavigationWorldSubsystem>()) {
        subsystem->UnregisterNavigationInvoker(GetOwner());
    }
}

void NavigationInvokerComponent::RegisterInvoker() noexcept {
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    auto* subsystem = world.GetSubsystem<NavigationWorldSubsystem>();
    if (subsystem == nullptr) {
        // UE는 조용히 아무것도 하지 않는다 — 원인을 한 번 남긴다(42.7절 차이 2).
        if (!missingNavigationWarned_) {
            missingNavigationWarned_ = true;
            Log::Warning(navigation::LogNavigation,
                         "NavigationInvokerComponent has no navigation system to register with "
                         "(World {World})",
                         world.Name());
        }

        return;
    }

    NavInvokerSettings settings;
    settings.generationRadius = static_cast<double>(tileGenerationRadius);
    settings.removalRadius = static_cast<double>(tileRemovalRadius);
    settings.supportedAgents = supportedAgents;
    // 반경·Actor 오류는 등록이 Warning을 남긴다.
    (void)subsystem->RegisterNavigationInvoker(GetOwner(), settings);
}

} // namespace rocks
