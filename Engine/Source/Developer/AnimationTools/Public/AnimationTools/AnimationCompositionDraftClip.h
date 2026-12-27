#pragma once

#include <Object/AssetId.h>

namespace rocks {

// 컴포지션 초안이 아는 클립 하나다(Docs/Design/AnimationComposition 13.4.1절). 에셋을 열지 않고
// 계산하도록 필요한 값만 갖는다.
struct AnimationCompositionDraftClip {
    AssetId asset{};
    // AnimationClipLength(초)다. 로드하지 못했으면 0이다. 그 클립의 세그먼트는 저장된 구간으로
    // 길이를 구하고, 자를 수 없다.
    double length = 0.0;
    float rateScale = 1.0f;
};

} // namespace rocks
