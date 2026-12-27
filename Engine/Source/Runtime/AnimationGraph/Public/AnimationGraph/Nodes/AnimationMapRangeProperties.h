#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 범위 바꾸기 노드의 속성이다(Docs/Design/AnimationGraph 13.4절).
ROCKS_STRUCT()
struct AnimationMapRangeProperties {
    ROCKS_GENERATED_BODY()

    // 참이면 들어오는 범위를 벗어난 값을 나가는 범위의 끝으로 자른다.
    ROCKS_PROPERTY(Edit, Category = "Map Range") bool clamp = true;
};

} // namespace rocks
