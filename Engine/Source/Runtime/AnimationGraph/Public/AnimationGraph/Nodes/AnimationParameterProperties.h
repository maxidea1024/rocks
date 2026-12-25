#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 파라미터를 읽는 노드의 속성이다(Docs/Design/AnimationGraph 13.4절).
ROCKS_STRUCT()
struct AnimationParameterProperties {
    ROCKS_GENERATED_BODY()

    // AnimationGraph::parameters에 있는 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") Name name;
};

} // namespace rocks
