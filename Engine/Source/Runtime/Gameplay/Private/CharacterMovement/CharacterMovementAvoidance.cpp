// 캐릭터 이동의 RVO 회피 몫이다(Docs/Design/AiRuntime 10.9절 — UE CharacterMovementComponent.cpp
// CalcAvoidanceVelocity·UpdateDefaultAvoidance·SetAvoidanceEnabled·SetAvoidanceVelocityLock).
#include "CharacterMovementInternal.h"

#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Navigation/AvoidanceManager.h>
#include <World/Navigation/IRvoAvoidance.generated.h>
#include <World/Navigation/NavAvoidanceMask.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 회피 속도가 바뀌었다고 보는 성분 허용치다(UE FVector::Equals 기본 KINDA_SMALL_NUMBER).
constexpr double AvoidanceVelocityTolerance = 1.0e-4;

} // namespace

Vec3d CharacterMovementComponent::RvoAvoidanceOrigin() const noexcept {
    const Optional<Vec3d> feet = FeetLocation();
    return feet.HasValue() ? feet.Value() : Vec3d();
}

float CharacterMovementComponent::RvoAvoidanceRadius() const noexcept {
    double radius = 0.0;
    double halfHeight = 0.0;
    return CapsuleSize(radius, halfHeight) ? static_cast<float>(radius) : 0.0f;
}

float CharacterMovementComponent::RvoAvoidanceHeight() const noexcept {
    double radius = 0.0;
    double halfHeight = 0.0;
    return CapsuleSize(radius, halfHeight) ? static_cast<float>(halfHeight) : 0.0f;
}

void CharacterMovementComponent::SetAvoidanceEnabled(bool enabled) noexcept {
    // UE SetAvoidanceEnabled(CMC:11750).
    if (settings_.useRvoAvoidance == enabled) {
        return;
    }

    settings_.useRvoAvoidance = enabled;
    const int32 oldUid = avoidanceUid_;
    avoidanceUid_ = 0;
    if (!HasWorld() || CharacterOwner().IsNull()) {
        return;
    }

    AvoidanceManager* avoidance = GetWorld().GetSubsystem<AvoidanceManager>();
    if (avoidance == nullptr) {
        return;
    }

    if (enabled) {
        (void)avoidance->RegisterMovementComponent(Handle(), settings_.avoidanceWeight);
    } else if (!avoidance->IsAutoPurgeEnabled()) {
        // 자동 정리가 아니면 바로 지운다(아무도 지우지 않아 남는다).
        avoidance->RemoveAvoidanceObject(oldUid);
    }
}

void CharacterMovementComponent::SetAvoidanceVelocityLock(AvoidanceManager& avoidance,
                                                          double duration) noexcept {
    avoidance.OverrideToMaxWeight(avoidanceUid_, duration);
    avoidanceLockVelocity_ = velocity_;
    avoidanceLockTimer_ = static_cast<float>(duration);
}

void CharacterMovementComponent::CalcAvoidanceVelocity(double deltaSeconds) noexcept {
    // UE CalcAvoidanceVelocity(CMC:4105 — 네트워크 역할 검사는 CR28).
    (void)deltaSeconds;
    if (!HasWorld()) {
        return;
    }

    AvoidanceManager* avoidance = GetWorld().GetSubsystem<AvoidanceManager>();
    if (settings_.avoidanceWeight >= 1.0f || avoidance == nullptr || CharacterOwner().IsNull()) {
        return;
    }

    double radius = 0.0;
    double halfHeight = 0.0;
    if (velocity_.LengthSquared() == 0.0 || !IsMovingOnGround() ||
        !CapsuleSize(radius, halfHeight)) {
        return;
    }

    if (avoidanceLockTimer_ > 0.0f) {
        // 잠긴 회피 이동을 그대로 한다.
        velocity_ = avoidanceLockVelocity_;
    } else {
        Vec3d avoided = avoidance->AvoidanceVelocityForComponent(Handle());
        if (settings_.useRvoPostProcess) {
            PostProcessAvoidanceVelocity(avoided);
        }

        const AvoidanceSettings& tuning = avoidance->Settings();
        if (!avoided.Equals(velocity_, AvoidanceVelocityTolerance)) {
            // 길을 틀었으니 잠시 고정한다(상대는 VO로 본다).
            velocity_ = avoided;
            SetAvoidanceVelocityLock(*avoidance, static_cast<double>(tuning.lockTimeAfterAvoid));
        } else {
            // 이번 frame 속도는 정해졌다 — 남은 frame 동안 VO로 다뤄진다.
            SetAvoidanceVelocityLock(*avoidance, static_cast<double>(tuning.lockTimeAfterClean));
        }
    }

    avoidance->UpdateRvo(Handle());
    wasAvoidanceUpdated_ = true;
}

void CharacterMovementComponent::UpdateDefaultAvoidance() noexcept {
    // UE UpdateDefaultAvoidance(CMC:4194).
    if (!settings_.useRvoAvoidance || !HasWorld()) {
        return;
    }

    AvoidanceManager* avoidance = GetWorld().GetSubsystem<AvoidanceManager>();
    double radius = 0.0;
    double halfHeight = 0.0;
    if (avoidance != nullptr && !wasAvoidanceUpdated_ && CapsuleSize(radius, halfHeight)) {
        avoidance->UpdateRvo(Handle());
        // clean 잠금(속도는 Velocity).
        SetAvoidanceVelocityLock(*avoidance,
                                 static_cast<double>(avoidance->Settings().lockTimeAfterClean));
    }

    wasAvoidanceUpdated_ = false;
}

} // namespace rocks
