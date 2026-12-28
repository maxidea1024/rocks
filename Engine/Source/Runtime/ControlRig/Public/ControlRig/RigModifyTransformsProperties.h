#pragma once

#include <ControlRig/RigModifyMode.h>
#include <Meta/Annotations.h>

namespace rocks {

// Modify Transforms 노드의 속성이다(Docs/Design/ControlRig 14.1절).
ROCKS_STRUCT()
struct RigModifyTransformsProperties {
    ROCKS_GENERATED_BODY()

    // 값으로 바꿀지 더할지, 그리고 무엇을 기준으로 한 값인지다.
    ROCKS_PROPERTY(Edit, Category = "Transform", DisplayName = "Mode")
    RigModifyMode mode = RigModifyMode::AdditiveLocal;
};

} // namespace rocks
