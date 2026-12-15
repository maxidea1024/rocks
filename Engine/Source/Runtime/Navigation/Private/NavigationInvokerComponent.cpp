// navigation invoker 컴포넌트다(UE UNavigationInvokerComponent — Docs/Design/EngineRuntime 42.3절).
#include "NavigationLog.h"

#include <Navigation/NavigationInvokerComponent.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

NavigationInvokerComponent::NavigationInvokerComponent(Allocator& allocator) noexcept
    : Component(allocator) {
}

Result<void> NavigationInvokerComponent::SetGenerationRadii(float generationRadius,
                                                            float removalRadius) noexcept {
    // 등록이 거부할 값을 필드에 남기지 않는다(getter와 등록 값이 어긋나지 않게).
    if (!NavInvokerRadiusValid(static_cast<double>(generationRadius)) ||
        !NavInvokerRadiusValid(static_cast<double>(removalRadius))) {
        Log::Warning(navigation::LogNavigation,
                     "NavigationInvokerComponent radii rejected: a radius is not finite, negative "
                     "or above {Max} cm (generation {Generation} cm, removal {Removal} cm)",
                     NavInvokerMaxRadius, generationRadius, removalRadius);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tileGenerationRadius = generationRadius;
    tileRemovalRadius = removalRadius;
    // UE는 등록 때 반경을 복사해 다시 켤 때까지 옛 값이다 — 등록된 동안이면 다시 등록한다(42.7절
    // 차이 1). 꺼진 Actor·Editor World처럼 OnEnable이 오지 않은 동안은 값만 바꾼다.
    if (invokerRegistered_) {
        RegisterInvoker();
    }

    return Result<void>::Success();
}

void NavigationInvokerComponent::OnEnable() noexcept {
    RegisterInvoker();
}

void NavigationInvokerComponent::OnDisable() noexcept {
    invokerRegistered_ = false;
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
        // navigation은 Game·Tryout·Editor World에만 있다. 게임 World에 없으면 설정 문제라 원인을
        // 한 번 남기고(UE는 조용하다 — 42.7절 차이 2), Preview·Inactive World는 조용히 둔다.
        const WorldKind kind = world.Kind();
        if (!missingNavigationWarned_ && (kind == WorldKind::Game || kind == WorldKind::Tryout)) {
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
    invokerRegistered_ = subsystem->RegisterNavigationInvoker(GetOwner(), settings).IsOk();
}

} // namespace rocks
