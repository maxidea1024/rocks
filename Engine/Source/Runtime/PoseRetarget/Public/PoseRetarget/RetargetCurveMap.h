#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 원본의 커브 하나를 다른 이름으로 넘긴다(Docs/Design/PoseRetarget 4.4절).
ROCKS_STRUCT()
struct RetargetCurveMap {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Curves") Name source;
    ROCKS_PROPERTY(Edit, Category = "Curves") Name target;
};

} // namespace rocks
