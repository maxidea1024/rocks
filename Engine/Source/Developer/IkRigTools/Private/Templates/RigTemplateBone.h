#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 템플릿의 본 하나다. 이름에는 뼈대마다 다른 앞부분("mixamorig:" 등)이 없다.
struct RigTemplateBone {
    StringView name;
    // 부모의 번호다. 뿌리는 −1이고, 부모는 늘 앞에 있다.
    int32 parent = -1;
};

} // namespace rocks
