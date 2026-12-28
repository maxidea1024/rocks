#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// IK step에서 대상 사슬 하나의 설정이다(Docs/Design/PoseRetarget 4.1절 — UE
// FIKRetargetRunIKRigChainSettings).
ROCKS_STRUCT()
struct RetargetIkChainSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 거짓이면 이 사슬의 목표가 없는 것처럼 푼다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Enabled") bool isEnabled = true;
    // 대상 본의 자리에서, 원본에서 구한 목표까지 가는 비율이다(0–1). 목표 step은 이 값에서
    // 시작한다.
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1, EnableIf = "isEnabled")
    float positionAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1, EnableIf = "isEnabled")
    float rotationAlpha = 1.0f;
    // 목표 step이 모두 고친 뒤의 목표가 당기는 세기를 아래 둘로 정한다.
    ROCKS_PROPERTY(Edit, Category = "Solve", EnableIf = "isEnabled")
    bool overridesGoalAlpha = false;
    ROCKS_PROPERTY(Edit, Category = "Solve", Min = 0, Max = 1, EnableIf = "overridesGoalAlpha")
    float goalPositionAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Solve", Min = 0, Max = 1, EnableIf = "overridesGoalAlpha")
    float goalRotationAlpha = 1.0f;
};

} // namespace rocks
