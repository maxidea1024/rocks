#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 여러 전이가 거쳐 가는 분기점의 속성이다(Docs/Design/AnimationGraph 6.1절, UE
// UAnimStateConduitNode).
ROCKS_STRUCT()
struct AnimationStateJunctionProperties {
    ROCKS_GENERATED_BODY()

    // 상태의 이름과도 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Junction") Name name;
};

} // namespace rocks
