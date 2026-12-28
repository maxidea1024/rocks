#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나를 늘이는 설정이다(Docs/Design/PoseRetarget 4.3절 — UE FRetargetStretchChainSettings).
ROCKS_STRUCT()
struct StretchChainSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    ROCKS_PROPERTY(Edit, Category = "Chain") bool isEnabled = false;
    // 0이면 지금 길이를 지키고, 1이면 원본 사슬의 지금 길이로 맞춘다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1, EnableIf = "isEnabled")
    float matchSourceLength = 0.0f;
    // 그 뒤에 길이에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, EnableIf = "isEnabled")
    float lengthScale = 1.0f;
};

} // namespace rocks
