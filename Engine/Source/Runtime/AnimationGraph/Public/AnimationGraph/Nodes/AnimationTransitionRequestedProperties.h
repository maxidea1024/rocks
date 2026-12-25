#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전이 요청이 왔는지 읽는 노드의 속성이다(Docs/Design/AnimationGraph 17.2절).
ROCKS_STRUCT()
struct AnimationTransitionRequestedProperties {
    ROCKS_GENERATED_BODY()

    // 요청의 이름이다. 비우면 컴파일하지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Transition Request") Name name;
};

} // namespace rocks
