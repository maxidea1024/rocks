#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/BodySettingsChange.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

// SkeletalMeshComponent의 PrimitiveComponent 경로다(Docs/Design/PhysicsModule 9.5절 8 PH9d3a — UE
// USkeletalMeshComponent::GetBodyInstance·GetMass·AddRadialImpulse·AddRadialForce·SetEnableGravity·
// IsGravityEnabled).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalPhysicsBodies{"WorldIntegration.SkeletalPhysics"};

// body 질량(kg)이다. 물리 상태가 가진 handle을 읽지 못하면 계약 위반이라 Warning 뒤 0이다.
double ReadBodyMass(const PhysicsScene& scene, PhysicsBodyHandle body, uint32 slot) noexcept {
    auto read = scene.ReadKinematics(body);
    if (!read) {
        Log::Warning(LogSkeletalPhysicsBodies,
                     "Skeletal mesh component #{Slot} could not read a ragdoll body mass ({Error})",
                     slot, read.Error());
        return 0.0;
    }

    return read.Value().mass;
}

} // namespace

PhysicsBodyHandle SkeletalMeshComponent::RootPhysicsBody() const noexcept {
    if (rootBody_ < 0 || static_cast<usize>(rootBody_) >= bodies_.Size()) {
        return PhysicsBodyHandle{};
    }

    return bodies_[static_cast<usize>(rootBody_)];
}

BodySettings* SkeletalMeshComponent::RootBodySettings() noexcept {
    // 루트 body가 없으면(물리 상태 없음 포함) UE GetBodyInstance()가 null인 것과 같다(setter
    // 무동작). 루트 body 형상이 없어 handle만 비면 UE처럼 값은 있다(값만 두고 장면에는 넣지
    // 않는다).
    if (rootBody_ < 0 || static_cast<usize>(rootBody_) >= bodyInstanceSettings_.Size()) {
        return nullptr;
    }

    return &bodyInstanceSettings_[static_cast<usize>(rootBody_)];
}

const BodySettings* SkeletalMeshComponent::RootBodySettings() const noexcept {
    if (rootBody_ < 0 || static_cast<usize>(rootBody_) >= bodyInstanceSettings_.Size()) {
        return nullptr;
    }

    return &bodyInstanceSettings_[static_cast<usize>(rootBody_)];
}

float SkeletalMeshComponent::GetMass() const noexcept {
    // UE: 유효한 body 질량의 합이고 경고하지 않는다.
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return 0.0f;
    }

    double mass = 0.0;
    for (const PhysicsBodyHandle body : bodies_) {
        if (!body.IsNull()) {
            mass += ReadBodyMass(*scene, body, Handle().slot);
        }
    }

    return static_cast<float>(mass);
}

float SkeletalMeshComponent::GetTotalMassBelowBone(Name bone) const noexcept {
    // UE: ForEachBodyBelow(bone, true, false)의 body 질량 합이다(무효 body는 0).
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return 0.0f;
    }

    double mass = 0.0;
    (void)ForEachBodyBelow(bone, true, false, [&](int32, PhysicsBodyHandle body) noexcept {
        if (!body.IsNull()) {
            mass += ReadBodyMass(*scene, body, Handle().slot);
        }
    });
    return static_cast<float>(mass);
}

void SkeletalMeshComponent::ApplyRadialToBodies(const BodyForce& force) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr || bodies_.IsEmpty()) {
        return;
    }

    // UE: 질량당 세기 = 세기 ÷ max(전체 질량, KINDA_SMALL_NUMBER), body 세기 = 질량 무관이면 세기,
    // 아니면 질량당 세기 × body 질량이다. 그래서 모든 body가 같은 속도 변화를 받는다.
    const double strengthPerMass =
        force.strength / math::Max(static_cast<double>(GetMass()), math::KindaSmallNumber<double>);
    BodyForce command = force;
    // 고정 스텝 밖이면 그 프레임의 모든 고정 스텝에 준다(PrimitiveComponent::ApplyBodyForce와
    // 같다).
    command.everyFixedStep = !GetWorld().InFixedSteps();
    for (usize body = 0; body < bodies_.Size(); ++body) {
        // UE AddRadialImpulseToBody·AddRadialForceToBody는 kinematic이 아닌 body에만 준다.
        if (!IsBodySimulating(static_cast<int32>(body))) {
            continue;
        }

        if (!force.massIndependent) {
            command.strength = strengthPerMass * ReadBodyMass(*scene, bodies_[body], Handle().slot);
        }

        scene->ApplyBodyForce(bodies_[body], command);
    }
}

void SkeletalMeshComponent::AddRadialImpulse(const Vec3d& origin, double radius, double strength,
                                             RadialFalloff falloff, bool velocityChange) noexcept {
    if (GetIgnoreRadialImpulse()) {
        return;
    }

    BodyForce force;
    force.kind = BodyForceKind::RadialImpulse;
    force.location = origin;
    force.radius = radius;
    force.strength = strength;
    force.falloff = falloff;
    force.massIndependent = velocityChange;
    ApplyRadialToBodies(force);
}

void SkeletalMeshComponent::AddRadialForce(const Vec3d& origin, double radius, double strength,
                                           RadialFalloff falloff,
                                           bool accelerationChange) noexcept {
    if (GetIgnoreRadialForce()) {
        return;
    }

    BodyForce force;
    force.kind = BodyForceKind::RadialForce;
    force.location = origin;
    force.radius = radius;
    force.strength = strength;
    force.falloff = falloff;
    force.massIndependent = accelerationChange;
    ApplyRadialToBodies(force);
}

void SkeletalMeshComponent::SetEnableGravity(bool enable) noexcept {
    // 컴포넌트 값은 다음 생성의 AND 입력이고 IsGravityEnabled가 읽는다.
    SetEnableGravityValue(enable);
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return;
    }

    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    for (usize body = 0; body < bodyInstanceSettings_.Size() && body < asset->bodies.Size();
         ++body) {
        // 에셋에서 중력을 끈 body는 켜지지 않는다(UE). 같은 값이면 아무것도 하지 않는다(UE
        // FBodyInstance::SetEnableGravity — 깨우지도 않는다).
        BodySettings& settings = bodyInstanceSettings_[body];
        const bool value = enable && asset->bodies[body].settings.enableGravity;
        if (settings.enableGravity == value) {
            continue;
        }

        settings.enableGravity = value;
        if (scene != nullptr && !bodies_[body].IsNull()) {
            scene->UpdateBodySettings(bodies_[body], settings, BodySettingsChange::Gravity);
        }
    }
}

bool SkeletalMeshComponent::IsGravityEnabled() const noexcept {
    return GetBodySettings().enableGravity;
}

} // namespace rocks
