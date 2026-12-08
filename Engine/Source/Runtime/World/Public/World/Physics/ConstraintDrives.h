#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Physics/AngularDriveMode.h>
#include <World/Physics/ConstraintDrive.h>

namespace rocks {

// constraint drive 전체다(UE FLinearDriveConstraint·FAngularDriveConstraint —
// Docs/Design/PhysicsModule 8.1·8.4절). 기본값은 UE 기본(모든 drive 꺼짐, 가속도 방식, Slerp)이다.
//
// 목표는 constraint 공간 값이다: positionTarget(cm)·velocityTarget(cm/s)은 부모 frame 축,
// orientationTarget은 부모 frame에서 본 자식 frame 자세(UE FRotator와 같은 도·식),
// angularVelocityTarget은 초당 회전 수(rev/s — UE 값, 장면이 ×2π)로 Slerp면 부모 frame 축,
// TwistAndSwing이면 자식 frame 축 성분이다(UE).
//
// solverValues가 참이면 각 drive 값에 Chaos 배율(×1.5)을 곱하지 않는다 — UE PhysicsHandle처럼
// solver 값을 바로 넣는 경로다(8.1절).
//
// 사용 예(경첩 모터 — twist를 초당 반 바퀴로):
//   ConstraintDrives drives;
//   drives.angularMode = AngularDriveMode::TwistAndSwing;
//   drives.twist.velocityDrive = true;
//   drives.angularVelocityTarget = Vec3d(0.5, 0.0, 0.0);
//   scene.SetConstraintDrives(handle, drives);
ROCKS_STRUCT()
struct ConstraintDrives {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Constraint", Units = "Centimeters",
                   Help = "Target position of the child frame in the parent frame.")
    Vec3d positionTarget = Vec3d::Zero();
    ROCKS_PROPERTY(Edit, Category = "Constraint", Units = "CentimetersPerSecond",
                   Help = "Target velocity of the child frame in the parent frame.")
    Vec3d velocityTarget = Vec3d::Zero();
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive along the constraint X axis.")
    ConstraintDrive linearX;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive along the constraint Y axis.")
    ConstraintDrive linearY;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive along the constraint Z axis.")
    ConstraintDrive linearZ;
    ROCKS_PROPERTY(Edit, Category = "Constraint",
                   Help = "Linear drive values are accelerations that ignore the body mass.")
    bool linearAccelerationMode = true;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive about the twist (X) axis.")
    ConstraintDrive twist;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive about the swing (Y and Z) axes.")
    ConstraintDrive swing;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Help = "Drive about all rotation axes together.")
    ConstraintDrive slerp;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Units = "Degrees",
                   Help = "Target orientation of the child frame in the parent frame.")
    Rotator<double> orientationTarget;
    ROCKS_PROPERTY(Edit, Category = "Constraint",
                   Help = "Target angular velocity in revolutions per second.")
    Vec3d angularVelocityTarget = Vec3d::Zero();
    ROCKS_PROPERTY(Edit, Category = "Constraint",
                   Help = "How the angular drives move the rotation.")
    AngularDriveMode angularMode = AngularDriveMode::Slerp;
    ROCKS_PROPERTY(Edit, Category = "Constraint",
                   Help = "Angular drive values are accelerations that ignore the body inertia.")
    bool angularAccelerationMode = true;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Advanced,
                   Help = "Pass the drive values to the solver unscaled (physics handle path).")
    bool solverValues = false;
};

} // namespace rocks
