#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Animation/Composition/CompositionBlendMode.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 재생할 때나 정지할 때 에셋의 블렌드 대신 쓰는 값이다(Docs/Design/AnimationComposition 6.1절).
struct AnimationCompositionBlendOverride {
    // 걸리는 시간(초)이다. 0 이상이고 유한하다.
    float time = 0.25f;
    BlendEasing easing = BlendEasing::Hermite;
    // Inertial이면 새 동작으로 바로 바꾸고 자세 차이를 time 동안 줄인다. easing과 customCurve는
    // 쓰지 않는다(7.4절).
    CompositionBlendMode mode = CompositionBlendMode::Standard;
    // easing이 Custom일 때 쓰는 FloatCurveAsset이다. 이미 로드돼 있어야 한다. 부른 순간에 사본을
    // 만들므로 그 뒤에는 에셋을 놓아도 된다.
    AssetId customCurve;
    // 메시의 스켈레톤에 있는 본별 블렌드 프로필(Skeleton::blendProfiles)이다. 비어 있으면 모든 본이
    // 같은 가중이다. 스켈레톤에 없으면 재생과 정지가 InvalidArgument로 실패한다. 메시나 에셋을
    // 기다리는 재생은 NotStarted(InvalidOptions)로 알린다.
    Name boneProfile;
};

} // namespace rocks
