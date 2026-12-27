#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 고르기 노드가 고르지 않은 입력을 다루는 방법이다(Docs/Design/AnimationGraph 14.8절, UE
// EBlendListChildUpdateMode). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationSelectUpdateMode : uint8 {
    // 보이는 입력만 갱신한다.
    WhenRelevant ROCKS_ENUMERATOR(DisplayName = "When Relevant") = 0,
    // 위와 같고, 보이지 않던 입력을 고르면 처음부터 재생한다.
    ResetOnActivate ROCKS_ENUMERATOR(DisplayName = "Reset On Activation") = 1,
    // 보이지 않는 입력도 시간을 진행한다.
    Always = 2
};

inline constexpr uint32 AnimationSelectUpdateModeCount = 3;

} // namespace rocks
