#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Object/AssetId.h>

namespace rocks {

// 재생할 때나 정지할 때 에셋의 블렌드 대신 쓰는 값이다(Docs/Design/AnimationComposition 6.1절).
struct AnimationCompositionBlendOverride {
    // 걸리는 시간(초)이다. 0 이상이고 유한하다.
    float time = 0.25f;
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때 쓰는 FloatCurveAsset이다. 이미 로드돼 있어야 한다. 부른 순간에 사본을
    // 만들므로 그 뒤에는 에셋을 놓아도 된다.
    AssetId customCurve;
};

} // namespace rocks
