#pragma once

#include <Base/Types.h>

namespace rocks {

// 남겨 달라고 부탁한 자세의 지금이다(AnimationCapturedPose::state).
enum class AnimationPoseCaptureState : uint8 {
    // 부탁한 뒤에 아직 평가하지 않았다.
    Waiting,
    // 마지막 평가에서 그 노드가 돌지 않았다. 그런 노드가 없거나, 갱신이나 평가가 실패했거나, 자리를
    // 잡지 못한 때도 이것이다.
    NotEvaluated,
    // 자세와 커브가 있다.
    Captured
};

} // namespace rocks
