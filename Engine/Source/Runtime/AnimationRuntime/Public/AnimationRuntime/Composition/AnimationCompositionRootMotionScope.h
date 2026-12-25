#pragma once

#include <Base/Types.h>

namespace rocks {

// 재생기가 모으는 root motion의 범위다(Docs/Design/AnimationComposition 6.8절).
enum class AnimationCompositionRootMotionScope : uint8 {
    // 모으지 않는다.
    None,
    // 활성인 동안의 움직임만 모은다. 블렌드 아웃을 시작하면 멈춘다.
    ActiveOnly,
    // 블렌드 아웃 중의 움직임까지 모은다. 가중은 부르는 쪽이 곱한다.
    All
};

} // namespace rocks
