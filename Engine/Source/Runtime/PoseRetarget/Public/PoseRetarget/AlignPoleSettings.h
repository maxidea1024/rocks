#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나의 무릎이나 팔꿈치가 향하는 쪽을 맞추는 설정이다(Docs/Design/PoseRetarget 4.3절 — UE
// FRetargetPoleVectorSettings).
ROCKS_STRUCT()
struct AlignPoleSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    ROCKS_PROPERTY(Edit, Category = "Chain") bool isEnabled = false;
    // 원본에 맞추는 세기다(0–1). angleOffset에는 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1, EnableIf = "isEnabled")
    float alpha = 1.0f;
    // 사슬의 시작에서 끝으로 그은 선 둘레로 더 돌린다(도).
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = -180, Max = 180, Units = "Degrees",
                   EnableIf = "isEnabled")
    float angleOffset = 0.0f;
    // 리타깃 pose에서 두 시작 본의 축이 어긋난 각을 지킨다. 본의 축을 짓는 법이 다른 두 뼈대에서
    // 켠다.
    ROCKS_PROPERTY(Edit, Category = "Chain", EnableIf = "isEnabled") bool keepsOffset = false;
};

} // namespace rocks
