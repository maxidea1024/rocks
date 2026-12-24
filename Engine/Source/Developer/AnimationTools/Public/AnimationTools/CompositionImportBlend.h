#pragma once

#include <Animation/Composition/AnimationCompositionBlend.h>
#include <Object/AssetId.h>

// 컴포지션 임포트 명세의 블렌드 하나다(Docs/Design/UnrealExchange 21.5절 —
// AnimationCompositionBlend). 기본값은 AnimationCompositionBlend와 같다.
namespace rocks {

struct CompositionImportBlend {
    // 블렌드 시간(초)이다.
    float time = 0.25f;
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때 쓰는 FloatCurveAsset이다(없으면 비운다).
    AssetId customCurve{};
};

} // namespace rocks
