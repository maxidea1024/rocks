#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetRotationMode.h>
#include <PoseRetarget/RetargetTranslationMode.h>

namespace rocks {

// 사슬 step에서 대상 사슬 하나의 설정이다(Docs/Design/PoseRetarget 3.2절 — UE
// FRetargetFKChainSettings).
ROCKS_STRUCT()
struct RetargetChainSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 거짓이면 리타깃 pose의 모양으로 부모를 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Enabled") bool isEnabled = true;
    ROCKS_PROPERTY(Edit, Category = "Chain", EnableIf = "isEnabled")
    RetargetRotationMode rotationMode = RetargetRotationMode::Interpolated;
    // 0이면 리타깃 pose의 회전, 1이면 옮긴 회전이다. 1보다 크면 움직임이 과장되고 음수면 뒤집힌다.
    ROCKS_PROPERTY(Edit, Category = "Chain", EnableIf = "isEnabled")
    float rotationAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Chain", EnableIf = "isEnabled")
    RetargetTranslationMode translationMode = RetargetTranslationMode::None;
    // 0이면 리타깃 pose의 자리, 1이면 옮긴 자리다. 범위는 rotationAlpha와 같다.
    ROCKS_PROPERTY(Edit, Category = "Chain", EnableIf = "isEnabled")
    float translationAlpha = 1.0f;
};

} // namespace rocks
