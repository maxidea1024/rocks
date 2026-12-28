#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나의 목표를 옮기고 돌리는 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetOffsetGoalsChainSettings).
ROCKS_STRUCT()
struct OffsetGoalSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 이 사슬의 세기다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Offset", Min = 0, Max = 1) float alpha = 1.0f;
    // 메시의 축으로 옮긴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Offset", Units = "Centimeters")
    Vec3 globalOffset = Vec3::Zero();
    // 돌린 뒤의 목표의 축으로 옮긴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Offset", Units = "Centimeters")
    Vec3 localOffset = Vec3::Zero();
    // 메시의 축으로 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Offset") Quatd globalRotationOffset = Quatd::Identity();
    // 목표의 축으로 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Offset") Quatd localRotationOffset = Quatd::Identity();
};

} // namespace rocks
