#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/WorldLog.h>

// NavMovementComponent다(UE UNavMovementComponent — Docs/Design/EngineRuntime 34.7절, CM12c).
namespace rocks {

NavMovementComponent::NavMovementComponent(Allocator& allocator) noexcept
    : MovementComponent(allocator) {
    // UE UNavMovementComponent 생성자(NavMovementComponent.cpp:23): 경로 추종 이동은 물리 볼륨을
    // 추적한다(Docs/Design/EngineRuntime 35.14절).
    SetComponentShouldUpdatePhysicsVolume(true);
}

Result<void>
NavMovementComponent::SetNavMovementProperties(const NavMovementProperties& properties) noexcept {
    if (!math::IsFinite(properties.fixedPathBrakingDistance) ||
        properties.fixedPathBrakingDistance < 0.0f) {
        return component_checks::Invalid();
    }

    navMovementProperties_ = properties;
    return Result<void>::Success();
}

void NavMovementComponent::RequestDirectMove(const Vec3d& moveVelocity, bool) noexcept {
    // UE RequestDirectMove(NavMovementComponent.cpp:132). 비유한 속도는 버리고 알린다(UE는 그대로
    // 대입한다 — 34.10절).
    if (!SetVelocity(moveVelocity)) {
        Log::Warning(LogWorld, "Ignored non-finite direct move velocity");
    }
}

void NavMovementComponent::RequestPathMove(const Vec3d&) noexcept {
    // UE RequestPathMove(:137): 기반은 아무것도 하지 않는다.
}

} // namespace rocks
