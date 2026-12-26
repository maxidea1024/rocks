// 캐릭터 이동의 RVO 회피 몫이다(Docs/Design/AiRuntime 10.9절 — UE CharacterMovementComponent.cpp
// CalcAvoidanceVelocity·UpdateDefaultAvoidance·SetAvoidanceEnabled·SetAvoidanceVelocityLock).
#include "CharacterMovementInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameplayTypes.h>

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

    ChangeSetting(&CharacterMovementSettings::useRvoAvoidance, enabled);
    ApplyAvoidanceEnabled();
}

void CharacterMovementComponent::ApplyAvoidanceEnabled() noexcept {
    const int32 oldUid = avoidanceUid_;
    const bool wasRegistered = avoidanceRegistered_;
    avoidanceUid_ = 0;
    avoidanceRegistered_ = false;
    if (!HasWorld() || CharacterOwner().IsNull()) {
        return;
    }

    if (settings_.useRvoAvoidance) {
        // 갱신 대상이 없으면 Tick이 등록한다.
        (void)RegisteredAvoidance();
        return;
    }

    AvoidanceManager* avoidance = GetWorld().GetSubsystem<AvoidanceManager>();
    if (avoidance != nullptr && wasRegistered && !avoidance->IsAutoPurgeEnabled()) {
        // 자동 정리가 아니면 바로 지운다(아무도 지우지 않아 남는다).
        avoidance->RemoveAvoidanceObject(oldUid);
    }
}

AvoidanceManager* CharacterMovementComponent::RegisteredAvoidance() noexcept {
    if (!HasWorld()) {
        return nullptr;
    }

    AvoidanceManager* avoidance = GetWorld().GetSubsystem<AvoidanceManager>();
    if (avoidance == nullptr) {
        if (!avoidanceManagerWarned_) {
            avoidanceManagerWarned_ = true;
            Log::Warning(LogGameplay,
                         "Character movement #{Slot} uses RVO avoidance but its world has no "
                         "avoidance manager; it does not avoid",
                         Handle().slot);
        }

        return nullptr;
    }

    // 원점(발)이 없는 자료를 넣지 않는다 — 갱신 대상이 생기면 등록한다.
    if (!avoidanceRegistered_ &&
        (UpdatedComponent().IsNull() ||
         !avoidance->RegisterMovementComponent(Handle(), settings_.avoidanceWeight))) {
        return nullptr;
    }

    return avoidance;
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

    if (settings_.avoidanceWeight >= 1.0f || CharacterOwner().IsNull()) {
        return;
    }

    AvoidanceManager* avoidance = RegisteredAvoidance();
    if (avoidance == nullptr) {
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

    AvoidanceManager* avoidance = wasAvoidanceUpdated_ ? nullptr : RegisteredAvoidance();
    double radius = 0.0;
    double halfHeight = 0.0;
    if (avoidance != nullptr && CapsuleSize(radius, halfHeight)) {
        avoidance->UpdateRvo(Handle());
        // clean 잠금(속도는 Velocity).
        SetAvoidanceVelocityLock(*avoidance,
                                 static_cast<double>(avoidance->Settings().lockTimeAfterClean));
    }

    wasAvoidanceUpdated_ = false;
}

} // namespace rocks
