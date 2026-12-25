#pragma once

#include <Base/Types.h>

namespace rocks {

// 재생이 마지막으로 시작한 블렌드의 종류다(Docs/Design/AnimationComposition 6.1절).
enum class AnimationCompositionBlendPhase : uint8 {
    // 블렌드 인을 시작했다. 끝난 뒤에도 활성인 동안은 이 값이다.
    In,
    // 끝에 가까워져 스스로 블렌드 아웃한다.
    AutoOut,
    // 정지 요청이나 다른 재생에 끊겼다. 되돌릴 수 없다.
    Stopped
};

} // namespace rocks
