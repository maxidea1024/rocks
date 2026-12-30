#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나의 목표를 고정하는 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FRetargetSpeedPlantingSettings).
ROCKS_STRUCT()
struct SpeedPlantGoalSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 원본의 발의 속도를 담은 커브다(cm/s). 비우면 이 사슬은 고정하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name speedCurve;
    // 전체 세기에 곱한다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1) float alpha = 1.0f;
};

} // namespace rocks
