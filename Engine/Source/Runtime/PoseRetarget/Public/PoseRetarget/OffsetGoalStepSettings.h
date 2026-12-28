#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/OffsetGoalSettings.h>

namespace rocks {

// 목표를 옮기고 돌리는 step의 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetOffsetGoalsOpSettings).
ROCKS_STRUCT()
struct OffsetGoalStepSettings {
    ROCKS_GENERATED_BODY()

    explicit OffsetGoalStepSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 전체 세기다(0–1). 0이면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Goals", Min = 0, Max = 1) float alpha = 1.0f;
    // 옮기기와 돌리기에 따로 곱한다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Goals", Min = 0, Max = 1) float translationAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Goals", Min = 0, Max = 1) float rotationAlpha = 1.0f;
    // 적지 않은 사슬은 기본값이다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<OffsetGoalSettings> chains;
};

} // namespace rocks
