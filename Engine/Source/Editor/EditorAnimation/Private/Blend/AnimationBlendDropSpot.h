#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>

namespace rocks::editor {

// 끄는 포인터가 가리키는 격자의 자리다(Docs/Design/AnimationBlend 10.5.4절).
struct AnimationBlendDropSpot {
    // AnimationBlendGrabDistance 안의 가장 가까운 표본이다.
    Optional<uint32> sample{};
    // 축 값이다(AnimationBlendGridView::FindValue). Shift를 누르고 있거나 축이 snapToGrid면 눈금에
    // 붙어 있다. 쓸 수 있는 축이 없으면 비어 있다.
    Optional<Vec2d> value{};
};

} // namespace rocks::editor
