#pragma once

#include <IkRig/IkHierarchyInput.h>

namespace rocks {

// 리타깃을 연결할 두 메시의 뼈대다. 연결하면서 복사한다.
struct RetargetBindInput {
    IkHierarchyInput source;
    IkHierarchyInput target;
};

} // namespace rocks
