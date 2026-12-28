#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/FloorGoalSettings.h>
#include <PoseRetarget/FloorToeSettings.h>
#include <PoseRetarget/RetargetForwardAxis.h>

namespace rocks {

// 발을 메시의 바닥(Z = 0)에 맞추는 step의 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetFloorConstraintOpSettings).
ROCKS_STRUCT()
struct FloorGoalStepSettings {
    ROCKS_GENERATED_BODY()

    explicit FloorGoalStepSettings(Allocator& allocator) noexcept
        : chains(allocator), toes(allocator) {
    }

    // 전체 세기다(0–1). 0이면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Goals", Min = 0, Max = 1) float alpha = 1.0f;
    // 리타깃 pose에서 발끝이 향하는 쪽이다.
    ROCKS_PROPERTY(Edit, Category = "Goals")
    RetargetForwardAxis forwardAxis = RetargetForwardAxis::PositiveY;
    // 원본의 발이 이보다 낮으면 그 높이를 그대로 쓴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Floor", Min = 0, Units = "Centimeters")
    float heightFalloffOffset = 8.0f;
    // 그 위로 이만큼 올라가는 동안 원래의 목표로 돌아간다(cm).
    ROCKS_PROPERTY(Edit, Category = "Floor", Min = 0, Units = "Centimeters")
    float heightFalloffDistance = 20.0f;

    // 적은 사슬만 맞춘다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<FloorGoalSettings> chains;
    // chains에서 켠 사슬의 발가락만 굽힌다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<FloorToeSettings> toes;
};

} // namespace rocks
