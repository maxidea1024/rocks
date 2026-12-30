#pragma once

#include <Base/Types.h>

namespace rocks {

// 구간 이벤트의 어느 끝을 옮기는지다(Docs/Design/AnimationComposition 13.16.3절).
enum class AnimationEventEdge : uint8 {
    Start,
    End
};

} // namespace rocks
