#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 블렌드의 축 위에 놓은 클립 하나다(UE FBlendSample — Docs/Design/AnimationBlend
// 3.1절).
ROCKS_STRUCT()
struct AnimationBlendSample {
    ROCKS_GENERATED_BODY()

    // AnimationBlend::clips의 번호다(AddAnimationBlendClip이 돌려준다).
    ROCKS_PROPERTY() uint32 clip = 0;
    // 축 값으로 나타낸 표본의 위치다. 축이 하나면 y는 0이다.
    ROCKS_PROPERTY() Vec2 position;
    // 클립의 rateScale에 곱하는 배율이다(유한, 0이 아님). 음수면 거꾸로 재생한다.
    ROCKS_PROPERTY() float rateScale = 1.0f;
    // 참이면 singleFrameTime의 자세 한 장만 쓴다(조준 자세). 시간이 흐르지 않는다.
    ROCKS_PROPERTY() bool useSingleFrame = false;
    // 클립 시간 기준 초다(0에서 클립 길이). useSingleFrame일 때만 쓴다.
    ROCKS_PROPERTY() float singleFrameTime = 0.0f;
    // 편집기의 "Analyze All"이 이 표본도 옮기는지다(10.4절).
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) bool includeInAnalyzeAll = true;
#endif
};

} // namespace rocks
