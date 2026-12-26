#pragma once

#include <Base/Compiler.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <World/Movement/MovementComponent.h>
#include <World/Navigation/NavAgentProperties.h>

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
// EngineRuntime 34.7·39.2절). 그 자체로는 움직이지 않는다. 경로 추종 컴포넌트
// (PathFollowingAgentComponent)를 handle로 기억해 멈춤을 알리고, 발 위치·충돌 원기둥·agent 크기·
// 제동 거리를 경로 추종에 준다.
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
    // SetFixedBrakingDistance가 받는 가장 작은 거리 초과값이다(UE UE_KINDA_SMALL_NUMBER).
    static constexpr float FixedBrakingDistanceMinimum = 1.0e-4f;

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

    // --- 경로 추종 접점(Docs/Design/EngineRuntime 39.2절 CR39a — UE INavMovementInterface) ---

    // 알릴 경로 추종 컴포넌트다(PathFollowingAgentComponent handle — 없으면 null).
    ObjectHandle PathFollowingAgent() const noexcept {
        return pathFollowingAgent_;
    }

    // 경로 추종 컴포넌트를 바꾼다(UE SetPathFollowingAgent — 경로 추종 쪽이 연결·해제한다).
    void SetPathFollowingAgent(ObjectHandle agent) noexcept {
        pathFollowingAgent_ = agent;
    }

    // 저장한 agent 속성이다(반경·높이 −1은 모름 — UE NavAgentProps).
    const NavAgentProperties& StoredNavAgentProperties() const noexcept {
        return navAgentProperties_;
    }

    // 오류: 반경·높이가 비유한이거나 −1(모름)이 아닌 음수.
    Result<void> SetNavAgentProperties(const NavAgentProperties& properties) noexcept;

    // 경로 찾기에 쓸 agent 속성이다(UE GetNavAgentPropertiesRef): 저장 값에,
    // updateNavAgentWithOwnersCollision이면 반경·높이를 지금 소유 Actor 충돌에서 덮는다(뿌리가
    // CapsuleComponent면 scale 적용 반경·반 높이 × 2, 아니면 Actor::SimpleCollisionCylinder —
    // UE UpdateNavAgent, NavMovementComponent.cpp:106–130). UE는 등록·크기 바뀜 때 갱신하고 Rocks는
    // 읽을 때 계산한다(ERD129 — 같은 값).
    NavAgentProperties NavAgentPropertiesForPaths() const noexcept;

    // 발 위치다(UE GetActorFeetLocation): 대상 위치 − (0, 0, 대상 bounds 상자 Z 반 크기). 대상이
    // 없으면 비었다(UE InvalidLocation). 캐릭터 이동은 capsule·중력 방향으로 재정의한다.
    virtual Optional<Vec3d> FeetLocation() const noexcept;

    // 소유 Actor의 충돌 원기둥이다(UE GetSimpleCollisionCylinder — 소유가 없으면 0).
    void SimpleCollisionCylinder(double& radius, double& halfHeight) const noexcept;

    // 경로 추종이 쓰는 최대 속도다(UE GetMaxSpeedForNavMovement — MaxSpeed()).
    double MaxSpeedForNavMovement() const noexcept {
        return MaxSpeed();
    }

    // 가속 경로 추종의 제동 거리(cm)다(UE GetPathFollowingBrakingDistance —
    // NavMovementInterface.cpp:37): useFixedBrakingDistanceForPaths면 fixedPathBrakingDistance,
    // 아니면 maxSpeed.
    virtual double PathFollowingBrakingDistance(double maxSpeed) const noexcept;

    // 고정 제동 거리를 켠다(UE SetFixedBrakingDistance — :43): distance > 1e-4일 때만.
    void SetFixedBrakingDistance(float distance) noexcept;

    // 경로 추종이 가속(입력)으로 움직이는지다(UE UseAccelerationForPathFollowing).
    bool UseAccelerationForPathFollowing() const noexcept {
        return navMovementProperties_.useAccelerationForPaths;
    }

    // 속도 0 뒤 StopActiveMovement(UE NavMovementComponent StopMovementImmediately).
    void StopMovementImmediately() noexcept override;

    // stopMovementAbortPaths면 경로 추종에 OnUnableToMove(this)를 알린다(UE StopActiveMovement —
    // NavMovementInterface.cpp:9). 캐릭터 이동은 가속·요청 속도도 지운다(재정의는 기반을 부른다).
    virtual void StopActiveMovement() noexcept;

    // 경로 추종을 끝내지 않고 속도만 0으로 한다(UE StopMovementKeepPathing — :23).
    void StopMovementKeepPathing() noexcept;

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

protected:
    // 재생성 뒤 native handle 옮기기(ScriptRuntime 31장 32.65절 c5d2-D2 표).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // 경로 추종 컴포넌트에 떨어짐 시작·착지를 알린다(UE GetPathFollowingAgent()->OnStartedFalling·
    // OnLanded — 파생 이동이 모드 바뀜·착지 처리에서 부른다). 없으면 아무것도 하지 않는다.
    void NotifyPathFollowingStartedFalling() noexcept;
    void NotifyPathFollowingLanded() noexcept;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "navMovementProperties", Edit,
                   Category = "Nav Movement", DisplayName = "Nav Movement Properties")
    NavMovementProperties navMovementProperties_;
    ROCKS_SETTER(AssignNavMovementProperties, navMovementProperties_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "navAgentProperties", Edit, Category = "Nav Movement",
                   DisplayName = "Movement Capabilities")
    NavAgentProperties navAgentProperties_;
    ROCKS_SETTER(AssignNavAgentProperties, navAgentProperties_)
    // 알릴 경로 추종 컴포넌트다(UE PathFollowingComp — 영속하지 않음).
    ROCKS_NATIVE() ObjectHandle pathFollowingAgent_;
};

} // namespace rocks
