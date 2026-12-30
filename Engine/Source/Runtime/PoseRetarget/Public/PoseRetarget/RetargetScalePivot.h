#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 원본의 크기를 바꿀 때 움직이지 않는 자리다(Docs/Design/PoseRetarget 4.4절).
ROCKS_ENUM()
enum class RetargetScalePivot : uint8 {
    // 메시의 원점이다.
    Origin,
    // 원본의 본이다. 그 본의 지금 자리를 따라간다.
    Bone,
};

} // namespace rocks
