#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 뼈대를 그린 viewport에서 클릭의 답이 가리킨 것이다(SkeletonViewPicker::Answer).
enum class SkeletonViewHit : uint8 {
    // 답이 늦었거나 가리킨 것을 알 수 없다. 고른 것을 바꾸지 않는다.
    Ignored,
    // 빈 곳이다.
    Nothing,
    // 본, 가상 본, 소켓이다.
    Item
};

} // namespace rocks::editor
