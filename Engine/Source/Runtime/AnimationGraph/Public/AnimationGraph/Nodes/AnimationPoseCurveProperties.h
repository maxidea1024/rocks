#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 커브의 값을 읽는 노드의 속성이다(Docs/Design/AnimationGraph 14.10절).
ROCKS_STRUCT()
struct AnimationPoseCurveProperties {
    ROCKS_GENERATED_BODY()

    // 마지막 결과에 이 커브가 없으면 0이다.
    ROCKS_PROPERTY(Edit, Category = "Curve", DisplayName = "Curve Name") Name name;
};

} // namespace rocks
