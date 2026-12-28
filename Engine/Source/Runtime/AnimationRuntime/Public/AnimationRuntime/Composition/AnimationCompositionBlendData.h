#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Animation/Composition/CompositionBlendMode.h>
#include <Core/Text/Name.h>
#include <Curves/TangentCurve.h>

namespace rocks {

// 블렌드 설정 하나의 재생 자료다(Docs/Design/AnimationComposition 4.5절). 커브 에셋 참조 대신
// 커브의 사본을 갖는다.
struct AnimationCompositionBlendData {
    explicit AnimationCompositionBlendData(Allocator& allocator) noexcept : customCurve(allocator) {
    }

    // 걸리는 시간(초)이다.
    float time = 0.0f;
    BlendEasing easing = BlendEasing::Hermite;
    CompositionBlendMode mode = CompositionBlendMode::Standard;
    // easing이 Custom이면 키가 하나 이상 있다. 아니면 비어 있다.
    TangentCurve customCurve;
    // 스켈레톤의 본별 블렌드 프로필이다. 비어 있으면 쓰지 않는다.
    Name boneProfile;
};

} // namespace rocks
