#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이름 붙은 이벤트와 그것을 부르는 노드의 속성이다. 이벤트의 이름은 문서에서 하나뿐이다.
ROCKS_STRUCT()
struct ControlRigEventProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Event") Name name;
};

} // namespace rocks
