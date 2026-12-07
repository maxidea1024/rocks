#pragma once

#include <Meta/Annotations.h>
#include <World/Movement/MovementComponent.h>

namespace rocks {

// 경로 추종이 이 이동을 어떻게 다룰지다(UE FNavMovementProperties — NavigationTypes.h:418–441,
// Docs/Design/EngineRuntime 34.7절). 경로 추종 연동은 내비게이션(CR30) 때 쓴다.
ROCKS_STRUCT()
struct NavMovementProperties {
    ROCKS_GENERATED_BODY()

    // useFixedBrakingDistanceForPaths일 때 쓰는 제동 거리(cm)다.
    ROCKS_PROPERTY(Edit, Category = "Nav Movement", EnableIf = "useFixedBrakingDistanceForPaths",
                   Units = "Centimeters",
                   Help = "Braking distance used for paths when the fixed distance is on.")
    float fixedPathBrakingDistance = 0.0f;
    // 내비 agent 반경·높이를 소유 Actor 충돌 capsule에서 가져온다.
    ROCKS_PROPERTY(Edit, Category = "Nav Movement",
                   Help = "Update the navigation agent size from the owner collision.")
    bool updateNavAgentWithOwnersCollision = true;
    // 경로 추종이 속도 대신 가속(입력)으로 움직인다.
    ROCKS_PROPERTY(Edit, Category = "Nav Movement",
                   Help = "Follow paths with acceleration instead of setting velocity.")
    bool useAccelerationForPaths = false;
    // 가속 경로 추종의 제동에 fixedPathBrakingDistance를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Nav Movement", EnableIf = "useAccelerationForPaths",
                   Help = "Use a fixed braking distance for paths.")
    bool useFixedBrakingDistanceForPaths = false;
    // StopMovementImmediately가 진행 중 경로 추종도 멈춘다.
    ROCKS_PROPERTY(Edit, Category = "Nav Movement",
                   Help = "Abort the path when movement is stopped.")
    bool stopMovementAbortPaths = true;
};

// 경로 추종(AI)이 움직일 수 있는 이동의 기반이다(UE UNavMovementComponent — abstract, Docs/Design/
// EngineRuntime 34.7절). 그 자체로는 움직이지 않는다. 경로 추종 agent 연동과 agent 속성은
// 내비게이션(CR30)·캐릭터 이동(CM13) 때 더한다.
//
// 사용 예(파생 — 경로 추종이 원하는 속도를 그대로 쓴다):
//   void RequestDirectMove(const Vec3d& velocity, bool) noexcept override {
//       (void)SetVelocity(velocity);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API NavMovementComponent : public MovementComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit NavMovementComponent(Allocator& allocator) noexcept;

    const NavMovementProperties& GetNavMovementProperties() const noexcept {
        return navMovementProperties_;
    }

    // 오류: fixedPathBrakingDistance가 음수·비유한.
    Result<void> SetNavMovementProperties(const NavMovementProperties& properties) noexcept;

    // useFixedBrakingDistanceForPaths를 끈다(UE ClearFixedBrakingDistance).
    void ClearFixedBrakingDistance() noexcept {
        navMovementProperties_.useFixedBrakingDistanceForPaths = false;
    }

    // 경로 추종이 원하는 속도(cm/s)를 준다(UE RequestDirectMove — 기본은 velocity를 그 값으로).
    // 비유한 값은 버리고 Warning을 남긴다.
    virtual void RequestDirectMove(const Vec3d& moveVelocity, bool forceMaxSpeed) noexcept;

    // 경로 추종이 이동 입력(단위 벡터가 최대 세기)을 준다(UE RequestPathMove — 기본은 아무것도 하지
    // 않는다, Pawn 이동이 입력으로 바꾼다).
    virtual void RequestPathMove(const Vec3d& moveInput) noexcept;

    // 위치가 맞으면 경로 추종을 멈출 수 있는지다(UE CanStopPathFollowing — 기본 참).
    virtual bool CanStopPathFollowing() const noexcept {
        return true;
    }

    // 이동 상태다(UE IsFalling 등 — 기반은 거짓, 캐릭터 이동이 재정의한다).
    virtual bool IsFalling() const noexcept {
        return false;
    }

    virtual bool IsMovingOnGround() const noexcept {
        return false;
    }

    virtual bool IsSwimming() const noexcept {
        return false;
    }

    virtual bool IsFlying() const noexcept {
        return false;
    }

    virtual bool IsCrouching() const noexcept {
        return false;
    }

private:
    ROCKS_PROPERTY(ReadOnly, Name = "navMovementProperties", Edit, Category = "Nav Movement",
                   DisplayName = "Nav Movement Properties")
    NavMovementProperties navMovementProperties_;
};

} // namespace rocks
