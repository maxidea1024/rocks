#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// UE FConstraintProfileProperties 끊김 문턱 기본값이다(E/Private/PhysicsEngine/
// ConstraintInstance.cpp:185–187).
inline constexpr double DefaultConstraintLinearBreakThreshold = 300.0;  // kg·cm/s²
inline constexpr double DefaultConstraintAngularBreakThreshold = 500.0; // kg·cm²/s²

// constraint 끊김 문턱이다(UE bLinearBreakable·LinearBreakThreshold·bAngularBreakable·
// AngularBreakThreshold — Docs/Design/PhysicsModule 8.1·8.4·8.5절).
//
// 켜진 쪽의 구속 힘(kg·cm/s²)·토크(kg·cm²/s²) 크기가 고정 스텝에서 문턱보다 크면 장면이
// constraint를 끊는다: 더는 작용하지 않고 칸·충돌 끔은 남으며(UE), desc의 onBroken으로 한 번
// 통지한다. 끊긴 constraint는 되살리지 않는다 — 다시 묶으려면 지우고 새로 만든다. 문턱은 0
// 이상이다(0이면 조금이라도 힘을 받으면 끊긴다).
//
// 사용 예(문짝을 세게 차면 떨어진다):
//   ConstraintBreakSettings breaking;
//   breaking.linearBreakable = true;
//   breaking.linearThreshold = 50000.0; // 500 N
//   desc.breaking = breaking;
ROCKS_STRUCT()
struct ConstraintBreakSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(
        Edit, Category = "Constraint", Advanced,
        Help = "Whether the constraint breaks when its linear force exceeds the threshold.")
    bool linearBreakable = false;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Advanced, Min = 0,
                   Help = "Force (kg*cm/s^2) needed to break the constraint.")
    double linearThreshold = DefaultConstraintLinearBreakThreshold;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Advanced,
                   Help = "Whether the constraint breaks when its torque exceeds the threshold.")
    bool angularBreakable = false;
    ROCKS_PROPERTY(Edit, Category = "Constraint", Advanced, Min = 0,
                   Help = "Torque (kg*cm^2/s^2) needed to break the constraint.")
    double angularThreshold = DefaultConstraintAngularBreakThreshold;
};

} // namespace rocks
