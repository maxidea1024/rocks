#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.generated.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Platform/PlatformMath.h>
#include <World/World.h>

// camera shake 원천이다(Docs/Design/EngineRuntime 37.12절 — UE CameraShakeSourceComponent.cpp).
namespace rocks {

namespace {

constexpr double LinearExponent = 1.0;
constexpr double QuadraticExponent = 2.0;

// World의 PlayerController마다 CameraDirector를 visit한다(UE GetPlayerControllerIterator).
template <typename F>
void ForEachPlayerDirector(World& world, F&& visit) noexcept {
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        ObjectHandle director;
        const bool controller = world
                                    .With<PlayerController>(actor,
                                                            [&](PlayerController& value) noexcept {
                                                                director =
                                                                    value.CameraDirectorHandle();
                                                            })
                                    .IsOk();
        if (!controller || director.IsNull()) {
            return;
        }

        (void)world.With<CameraDirector>(
            director, [&](CameraDirector& camera) noexcept { visit(director, camera); });
    });
}

} // namespace

CameraShakeSourceComponent::CameraShakeSourceComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), cameraShake_(allocator) {
}

Result<void> CameraShakeSourceComponent::SetInnerAttenuationRadius(double radius) noexcept {
    if (!math::IsFinite(radius)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    innerAttenuationRadius_ = radius;
    return Result<void>::Success();
}

Result<void> CameraShakeSourceComponent::SetOuterAttenuationRadius(double radius) noexcept {
    if (!math::IsFinite(radius)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    outerAttenuationRadius_ = radius;
    return Result<void>::Success();
}

double CameraShakeSourceComponent::GetAttenuationFactor(const Vec3d& location) const noexcept {
    // UE GetAttenuationFactor(CameraShakeSourceComponent.cpp:185–207).
    const Vec3d toSource = WorldLocation() - location;
    const double exponent =
        attenuation_ == CameraShakeAttenuation::Quadratic ? QuadraticExponent : LinearExponent;
    if (innerAttenuationRadius_ < outerAttenuationRadius_) {
        const double distance = (toSource.Length() - innerAttenuationRadius_) /
                                (outerAttenuationRadius_ - innerAttenuationRadius_);
        return platform::PlatformMath::Pow(1.0 - math::Clamp(distance, 0.0, 1.0), exponent);
    }

    if (outerAttenuationRadius_ > 0.0) {
        // outer 밖에서 끊는다.
        return toSource.LengthSquared() < outerAttenuationRadius_ * outerAttenuationRadius_ ? 1.0
                                                                                            : 0.0;
    }

    return 1.0;
}

void CameraShakeSourceComponent::Start() noexcept {
    if (cameraShake_.patterns.Size() == 0) {
        Log::Error(LogGameplay, "Camera shake source #{Slot} has no camera shake pattern to start",
                   Handle().slot);
        return;
    }

    StartCameraShake(cameraShake_);
}

void CameraShakeSourceComponent::StartCameraShake(const CameraShakeDefinition& definition,
                                                  const CameraShakeStartParams& params) noexcept {
    if (GetState() == ComponentState::PendingDestroy) {
        return;
    }

    CameraShakeStartParams sourced = params;
    sourced.source = Handle();
    ForEachPlayerDirector(GetWorld(), [&](ObjectHandle director, CameraDirector& camera) noexcept {
        auto started = camera.StartCameraShake(definition, sourced);
        if (!started) {
            Log::Warning(LogGameplay,
                         "Camera director #{Slot} could not start a camera shake from source "
                         "#{Source}: {Error}",
                         director.slot, Handle().slot, ErrorCodeName(started.Error()));
        }
    });
}

void CameraShakeSourceComponent::StopAllCameraShakesOfType(const CameraShakeDefinition& definition,
                                                           bool immediately) noexcept {
    const ObjectHandle self = Handle();
    ForEachPlayerDirector(GetWorld(), [&](ObjectHandle, CameraDirector& camera) noexcept {
        camera.StopAllInstancesOfCameraShakeFromSource(definition, self, immediately);
    });
}

void CameraShakeSourceComponent::StopAllCameraShakes(bool immediately) noexcept {
    const ObjectHandle self = Handle();
    ForEachPlayerDirector(GetWorld(), [&](ObjectHandle, CameraDirector& camera) noexcept {
        camera.StopAllCameraShakesFromSource(self, immediately);
    });
}

void CameraShakeSourceComponent::OnStart() noexcept {
    SceneComponent::OnStart();
    if (autoStart_) {
        Start();
    }
}

void CameraShakeSourceComponent::OnDestroy(EndPlayReason reason) noexcept {
    // UE EndPlay: 이 원천의 shake를 바로 멈춘다.
    StopAllCameraShakes(true);
    SceneComponent::OnDestroy(reason);
}

} // namespace rocks
