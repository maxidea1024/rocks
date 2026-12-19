#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스켈레탈 메시가 pose를 어디서 얻는지다(UE EAnimationMode — 값 순서 그대로,
// Docs/Design/EngineRuntime 38.9절). 적용은 CM7e(단일 클립)·애니메이션 그래프 단계다.
ROCKS_ENUM()
enum class AnimationMode : uint8 {
    // 애니메이션 그래프(UE Animation Blueprint — 그래프 단계 전까지 pose를 평가하지 않는다).
    // 표시 이름만 Rocks식이고 열거자·직렬화 이름은 그래프 단계에서 바꾼다(38.9절).
    AnimationBlueprint ROCKS_ENUMERATOR(DisplayName = "Animation Graph") = 0,
    // 애니메이션 에셋 하나를 재생한다(animationToPlay).
    AnimationSingleNode = 1,
    // 엔진이 pose 평가 방식을 정하지 않는다(외부 체계가 정한다).
    AnimationCustomMode = 2,
};

} // namespace rocks
