#pragma once

#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

// 스크립트 condition과 consideration의 값이다(Docs/Design/StateTree 13.4절). 객체는 평가 사이에
// 남아야 하므로 StateTreeScriptTestRuntimeData에 있다.
ROCKS_STRUCT()
struct StateTreeScriptTestInstanceData {
    ROCKS_GENERATED_BODY()

    // 스크립트의 같은 이름 필드에 평가마다 쓸 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") PropertyBag inputs;
};

} // namespace rocks
