#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본 하나와 그 자손의 표본 가중이 바뀌는 속도다(UE FPerBoneInterpolation —
// Docs/Design/AnimationBlend 5.2절). 겹치면 더 가까운 본의 것을 쓴다.
ROCKS_STRUCT()
struct AnimationBlendBoneSpeed {
    ROCKS_GENERATED_BODY()

    // 스켈레톤이나 메시에 없는 본은 쓸 때 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing") Name bone;
    // 가중이 1초에 바뀌는 양이다(유한, 0 이상). 0이면 바로 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing", Min = 0, DisplayName = "Weight Speed")
    float speed = 6.0f;
};

} // namespace rocks
