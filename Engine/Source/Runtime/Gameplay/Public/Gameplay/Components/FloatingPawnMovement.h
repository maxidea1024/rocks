#pragma once

#include <Base/Compiler.h>
#include <Gameplay/Components/PawnMovementComponent.h>
#include <Meta/Annotations.h>

namespace rocks {

// 중력 없이 떠서 움직이는 Pawn 이동이다(UE UFloatingPawnMovement — Docs/Design/EngineRuntime
// 34.7절). 소유 Pawn의 이동 입력을 가속·감속·회전 가속(turningBoost)으로 속도에 반영하고, sweep으로
// 움직여 막히면 면을 따라 미끄러진다. 로컬 Controller가 조종할 때만 움직인다.
//
// 사용 예(Pawn OnAwake — root가 충돌 형상):
//   auto move = GetWorld().AddComponent<FloatingPawnMovement>(Handle());
//   GetWorld().With<FloatingPawnMovement>(move.Value(), [](FloatingPawnMovement& m) noexcept {
//       return m.SetMaxSpeed(600.0);   // 6 m/s
//   });
//   // 입력 바인딩에서: AddMovementInput(forward, axis);
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Floating Pawn Movement", Category = "Movement")
class ROCKS_GAMEPLAY_API FloatingPawnMovement : public PawnMovementComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값(FloatingPawnMovement.cpp:11–21)과 움직이지 않는 이동량(cm — UE
    // IsNearlyZero(1e-6))이다.
    static constexpr double DefaultMaxSpeed = 1200.0;
    static constexpr double DefaultAcceleration = 4000.0;
    static constexpr double DefaultDeceleration = 8000.0;
    static constexpr double DefaultTurningBoost = 8.0;
    static constexpr double MinMoveDelta = 1.0e-6;

    explicit FloatingPawnMovement(Allocator& allocator) noexcept;

    // 최대 속도(cm/s)다.
    double MaxSpeed() const noexcept override {
        return maxSpeed_;
    }

    // 오류: 음수·비유한.
    Result<void> SetMaxSpeed(double speed) noexcept;

    // 입력 방향 가속(cm/s²)이다(UE는 절댓값을 쓴다).
    double Acceleration() const noexcept {
        return acceleration_;
    }

    // 오류: 비유한.
    Result<void> SetAcceleration(double acceleration) noexcept;

    // 입력이 없을 때 감속(cm/s²)이다(UE는 절댓값을 쓴다).
    double Deceleration() const noexcept {
        return deceleration_;
    }

    // 오류: 비유한.
    Result<void> SetDeceleration(double deceleration) noexcept;

    // 방향을 바꿀 때 속도 크기를 늘리지 않고 방향만 빨리 돌리는 배율이다.
    double TurningBoost() const noexcept {
        return turningBoost_;
    }

    // 오류: 음수·비유한(UE ClampMin 0).
    Result<void> SetTurningBoost(double boost) noexcept;

    // 기반 침투 해소 결과를 이번 Tick의 위치 보정에 모은다(UE ResolvePenetrationImpl — 반환 값은
    // 모은 값이다, UE와 같다). 위치가 보정된 Tick은 위치 차로 속도를 다시 구하지 않는다.
    Result<bool> ResolvePenetration(const Vec3d& adjustment, const HitResult& hit,
                                    const Quatd& rotation) noexcept override;

protected:
    void OnTick(const TickContext& context) noexcept override;

    // deltaSeconds로 한 Tick을 돈다(UE TickComponent — FloatingPawnMovement.cpp:23–81). Spectator가
    // 시간 배율을 무시한 delta로 부른다.
    void TickFloating(const TickContext& context, double deltaSeconds) noexcept;

    // 이동 입력을 속도에 반영하고 입력을 소비한다(UE ApplyControlInputToVelocity — :103–145).
    virtual void ApplyControlInputToVelocity(double deltaSeconds) noexcept;

    // KillZ 아래면 속도 Z를 위로 고친다(UE LimitWorldBounds — :87–103, Docs/Design/WorldSettings
    // 3.4.4절): 경계 검사가 켜져 있고 대상 위치 Z < killZ면 속도 Z = min(최대 속도, killZ − Z +
    // 2)이고 참, 아니면 거짓이다. 입력 적용 뒤·이동 전에 부른다.
    virtual bool LimitWorldBounds() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "deceleration", Edit,
                   Category = "Floating Pawn Movement")
    double deceleration_ = DefaultDeceleration;
    ROCKS_SETTER(AssignDeceleration, deceleration_)

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "maxSpeed", Edit, Category = "Floating Pawn Movement",
                   Min = 0, Units = "CentimetersPerSecond")
    double maxSpeed_ = DefaultMaxSpeed;
    ROCKS_SETTER(AssignMaxSpeed, maxSpeed_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "acceleration", Edit,
                   Category = "Floating Pawn Movement")
    double acceleration_ = DefaultAcceleration;
    ROCKS_SETTER(AssignAcceleration, acceleration_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "turningBoost", Edit,
                   Category = "Floating Pawn Movement", Min = 0,
                   Help = "Extra acceleration when turning away from the current velocity.")
    double turningBoost_ = DefaultTurningBoost;
    ROCKS_SETTER(AssignTurningBoost, turningBoost_)
    // 이번 Tick에 침투 해소로 위치가 보정됐는지다(UE bPositionCorrected — 영속하지 않음).
    ROCKS_NATIVE() bool positionCorrected_ = false;
};

} // namespace rocks
