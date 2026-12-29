#pragma once

#include <Base/Types.h>

namespace rocks {

// 옮길 에셋의 종류다(ClipRetargetItem::kind).
enum class ClipRetargetKind : uint8 {
    Clip,
    // AnimationComposition이다. 쓰는 클립을 모두 만든 뒤에 만든다.
    Composition
};

} // namespace rocks
