#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리타깃 pose에서 본 하나를 돌린 것이다.
ROCKS_STRUCT()
struct RetargetBoneRotation {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Bone") Name bone;
    // 메시 기준 pose의 회전에서 본의 축으로 더 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Bone") Quatd rotation = Quatd::Identity();
};

} // namespace rocks
