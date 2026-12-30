#pragma once

#include <Core/Math/Vector2.h>

namespace rocks::editor {

// 끌어 온 클립을 놓을 자리 표시다(Docs/Design/AnimationBlend 10.5.4절).
struct AnimationBlendDropMark {
    // 축 값이다.
    Vec2d value;
    // 거짓이면 놓을 수 없다는 색으로 그린다.
    bool isAllowed = true;

    bool operator==(const AnimationBlendDropMark&) const noexcept = default;
};

} // namespace rocks::editor
