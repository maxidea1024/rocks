#pragma once

#include <Base/Types.h>

namespace rocks {

// 새로 집은 요소를 고른 것에 합치는 방법이다(Docs/Design/MeshModeling 7.2절).
enum class MeshSelectionAction : uint8 {
    // 집은 것만 남긴다.
    Replace,
    Add,
    Remove,
    // 고른 것은 빼고 아닌 것은 더한다.
    Toggle
};

} // namespace rocks
