#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Base/Types.h>

namespace rocks {

struct TangentCurve;

// 재생 가중이 from에서 to로 가는 변화 하나다(Docs/Design/AnimationComposition 5.4절). 경과 시간은
// 컴포넌트의 애니메이션 시간이고 재생 배율과 일시정지의 영향을 받지 않는다.
struct AnimationCompositionWeightSpan {
    // 이 변화가 시작한 경과 시간(초)이다.
    double startTime = 0.0;
    float from = 0.0f;
    float to = 1.0f;
    // 걸리는 시간(초, 0 이상)이다. 0이면 바로 to다.
    double blendTime = 0.0;
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때 쓰는 커브다(키가 하나 이상). 재생 자료가 소유한다.
    const TangentCurve* customCurve = nullptr;
};

} // namespace rocks
