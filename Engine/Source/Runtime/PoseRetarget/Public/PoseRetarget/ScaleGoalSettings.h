#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나의 목표의 자리에 곱하는 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetScaleGoalsChainSettings).
ROCKS_STRUCT()
struct ScaleGoalSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 바닥에서 잰 높이에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0) float scaleVertical = 1.0f;
    // 메시의 원점에서 잰 수평 거리에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0) float scaleHorizontal = 1.0f;
    // 대상 사슬의 시작에서 목표까지의 거리에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0) float scaleAlongChain = 1.0f;
};

} // namespace rocks
