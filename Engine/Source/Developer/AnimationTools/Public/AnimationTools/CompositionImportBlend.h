#pragma once

#include <Animation/Composition/AnimationCompositionBlend.h>
#include <Core/Text/StringView.h>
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
    // Inertial이면 easing과 customCurve를 쓰지 않는다. 값은 그대로 옮긴다.
    CompositionBlendMode mode = CompositionBlendMode::Standard;
    // 스켈레톤의 본별 블렌드 프로필 이름이다(없으면 비운다). 스켈레톤에 없는 이름은 임포트한 뒤의
    // 검증이 경고로 알린다.
    StringView boneProfile{};
};

} // namespace rocks
