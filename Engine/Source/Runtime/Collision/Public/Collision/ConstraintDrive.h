#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// UE FConstraintDrive 기본값이다(E/Classes/PhysicsEngine/ConstraintDrives.h:42–80).
inline constexpr double DefaultConstraintDriveStiffness = 50.0;
inline constexpr double DefaultConstraintDriveDamping = 1.0;

// drive 한 축(선형 X·Y·Z, twist·swing·slerp)의 값이다(UE FConstraintDrive —
// Docs/Design/PhysicsModule 8.1·8.4절).
//
// stiffness는 positionDrive가 켜졌을 때만 목표 위치·자세로 끌고, damping은 velocityDrive가 켜졌을
// 때만 목표 속도로 끈다(UE). 값은 UE 값이다: 가속도 방식(ConstraintDrives의 accelerationMode)이면
// 질량과 무관한 1/s²·1/s, 힘 방식이면 kg/s²·kg/s(각은 kg·cm²/s²/rad·kg·cm²/s/rad)이고 장면이 각
// drive에 Chaos 배율(×1.5)을 곱한다. maxForce는 0이면 무제한이고, 가속도 방식이면
// cm/s²·rad/s²(장면이 그 축의 유효 질량을 곱한다), 힘 방식이면 kg·cm/s²·kg·cm²/s²다. 모두 0
// 이상이다. Locked 축의 drive는 쓰지 않는다.
//
// 사용 예:
//   ConstraintDrive drive;
//   drive.positionDrive = true;   // stiffness 50으로 목표 위치에 끈다
//   drive.velocityDrive = true;   // damping 1로 목표 속도에 맞춘다
ROCKS_STRUCT()
struct ConstraintDrive {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Help = "Strength of the position drive.")
    double stiffness = DefaultConstraintDriveStiffness;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0, Help = "Strength of the velocity drive.")
    double damping = DefaultConstraintDriveDamping;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Min = 0,
                   Help =
                       "Largest force (or acceleration in acceleration mode) the drive may apply. "
                       "0 means no limit.")
    double maxForce = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive toward the target position.")
    bool positionDrive = false;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive toward the target velocity.")
    bool velocityDrive = false;
};

} // namespace rocks
