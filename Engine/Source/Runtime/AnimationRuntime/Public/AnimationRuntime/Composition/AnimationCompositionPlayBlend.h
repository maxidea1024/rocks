#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Animation/Composition/CompositionBlendMode.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <Curves/TangentCurve.h>

namespace rocks {

// 재생기에 넘기는 블렌드 하나다(Docs/Design/AnimationComposition 6.1절).
struct AnimationCompositionPlayBlend {
    // 걸리는 시간(초)이다. 0 이상이고 유한하다.
    float time = 0.0f;
    BlendEasing easing = BlendEasing::Hermite;
    // Inertial이면 가중을 바로 바꾸고 time 동안의 관성 블렌드를 요청한다(7.4절).
    CompositionBlendMode mode = CompositionBlendMode::Standard;
    // easing이 Custom일 때 쓰는 커브다(키가 하나 이상). 재생이 끝날 때까지 함께 쥔다.
    SharedPtr<const TangentCurve> customCurve;
    // 메시의 스켈레톤에 있는 본별 블렌드 프로필이다(7.3절). 비어 있으면 쓰지 않는다. 재생기는
    // 있는지 보지 않는다.
    Name boneProfile;
};

} // namespace rocks
