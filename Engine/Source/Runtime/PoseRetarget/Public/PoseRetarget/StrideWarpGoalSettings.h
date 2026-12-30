#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나의 목표를 보폭에 맞춰 옮기는 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FRetargetStrideWarpChainSettings).
ROCKS_STRUCT()
struct StrideWarpGoalSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 거짓이면 이 사슬의 목표를 건드리지 않고, 방향을 구할 때도 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Enabled") bool isEnabled = true;
    // 전체 세기에 곱한다(0–1). 0이어도 방향을 구할 때는 본다.
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1, EnableIf = "isEnabled")
    float alpha = 1.0f;
};

} // namespace rocks
