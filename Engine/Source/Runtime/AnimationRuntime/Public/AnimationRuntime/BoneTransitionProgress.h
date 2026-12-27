#pragma once

#include <Animation/Composition/BlendEasing.h>

namespace rocks {

struct TangentCurve;

// 한 pose에서 다른 pose로 섞는 일이 얼마나 진행됐는지다(BoneTransitionWeight.h의 인자).
struct BoneTransitionProgress {
    BlendEasing easing = BlendEasing::Linear;
    // easing이 Custom일 때 쓰는 커브다. 키가 하나 이상 있다.
    const TangentCurve* customCurve = nullptr;
    // 지난 시간의 비율(0–1)이다. 곡선을 적용하기 전이다.
    float alpha = 0.0f;
};

} // namespace rocks
