#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <World/Physics/ConstraintMotion.h>

namespace rocks {

// UE FConstraintBaseParams 기본값이다(E/Private/PhysicsEngine/ConstraintTypes.cpp:33–41).
inline constexpr double DefaultConstraintSoftStiffness = 50.0;
inline constexpr double DefaultConstraintSoftDamping = 5.0;
// UE 각 한계 기본 각도다(도 — ConstraintTypes.cpp:54–70).
inline constexpr double DefaultConstraintAngularLimitDegrees = 45.0;

// soft limit 값이다(UE FConstraintBaseParams — Docs/Design/PhysicsModule 8.1절). soft가 거짓이면
// hard 한계다. stiffness·damping은 UE 값(장면이 Chaos 배율을 곱한다 — 8.4절)이고 0 이상이다.
// restitution은 0–1이다(PH8e3 전에는 쓰지 않고 Warning — 8.4절).
ROCKS_STRUCT()
struct ConstraintSoftLimit {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Constraint",
                   Help = "Use a soft (spring) limit instead of a hard limit.")
    bool soft = false;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Help = "Stiffness of the soft limit.")
    double stiffness = DefaultConstraintSoftStiffness;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Help = "Damping of the soft limit.")
    double damping = DefaultConstraintSoftDamping;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Max = 1,
                   Help = "Bounciness when the limit is hit.")
    double restitution = 0.0;
};

// constraint 한계다(UE FLinearConstraint·FConeConstraint·FTwistConstraint — 8.1·8.2절). 기본값은 UE
// 기본(선형 Locked, 각 Free, 각 45°, 선형 hard, 각 soft)이다.
//
// 축은 constraint frame 기준이다: 선형 X·Y·Z, Twist = X축 회전, Swing1 = Z축 회전, Swing2 = Y축
// 회전. linearLimit은 Limited 선형 축이 함께 쓰는 반지름(cm, frame scale을 곱한 값)이다 — Limited
// 축이 하나면 평면, 둘 이상이면 UE는 원기둥·구다(PH8e2 전에는 축마다 상자 — Warning). 각 한계는
// 대칭 각도(도, 0–180)다.
//
// 사용 예:
//   ConstraintLimits limits;
//   limits.linearX = ConstraintMotion::Free;            // X로 미끄러지는 경첩
//   limits.twist = ConstraintMotion::Limited;
//   limits.twistLimitDegrees = 30.0;
//   scene.SetConstraintLimits(handle, limits);
ROCKS_STRUCT()
struct ConstraintLimits {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Motion along the constraint X axis.")
    ConstraintMotion linearX = ConstraintMotion::Locked;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Motion along the constraint Y axis.")
    ConstraintMotion linearY = ConstraintMotion::Locked;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Motion along the constraint Z axis.")
    ConstraintMotion linearZ = ConstraintMotion::Locked;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Units = "Centimeters",
                   Help = "Distance allowed for limited linear axes.")
    double linearLimit = 0.0;
    // UE FLinearConstraint는 stiffness·damping 기본이 0이다(ConstraintTypes.cpp:43–52).
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Soft limit of the linear axes.")
    ConstraintSoftLimit linearSoft{false, 0.0, 0.0, 0.0};
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Rotation about the constraint Z axis.")
    ConstraintMotion swing1 = ConstraintMotion::Free;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Rotation about the constraint Y axis.")
    ConstraintMotion swing2 = ConstraintMotion::Free;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Rotation about the constraint X axis.")
    ConstraintMotion twist = ConstraintMotion::Free;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Max = 180, Units = "Degrees",
                   Help = "Symmetric limit angle of swing 1.")
    double swing1LimitDegrees = DefaultConstraintAngularLimitDegrees;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Max = 180, Units = "Degrees",
                   Help = "Symmetric limit angle of swing 2.")
    double swing2LimitDegrees = DefaultConstraintAngularLimitDegrees;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Max = 180, Units = "Degrees",
                   Help = "Symmetric limit angle of twist.")
    double twistLimitDegrees = DefaultConstraintAngularLimitDegrees;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Soft limit of the swing axes.")
    ConstraintSoftLimit swingSoft{true, DefaultConstraintSoftStiffness,
                                  DefaultConstraintSoftDamping, 0.0};
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Soft limit of the twist axis.")
    ConstraintSoftLimit twistSoft{true, DefaultConstraintSoftStiffness,
                                  DefaultConstraintSoftDamping, 0.0};
};

} // namespace rocks
