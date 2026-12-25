#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 블렌드 재생 노드의 속성이다(Docs/Design/AnimationGraph 13.5절).
ROCKS_STRUCT()
struct AnimationBlendNodeProperties {
    ROCKS_GENERATED_BODY()

    // AnimationBlend의 id다.
    ROCKS_PROPERTY() Guid blend;
    // 거짓이면 끝에서 멈춘다.
    ROCKS_PROPERTY(Edit, Category = "Playback") bool loop = true;
    // 쓰이지 않다가 다시 쓰이면 처음부터 재생한다.
    ROCKS_PROPERTY(Edit, Category = "Playback", DisplayName = "Reset When Relevant")
    bool resetOnRelevant = false;
    // 켜면 상태 기계의 자동 전이와 남은 시간이 이 재생을 세지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Playback", DisplayName = "Ignore for Automatic Transitions")
    bool ignoreForAutomatic = false;
};

} // namespace rocks
