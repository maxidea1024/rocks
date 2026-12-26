#pragma once

#include <Animation/AnimationClip.h>
#include <Object/AssetId.h>

namespace rocks {

// 블렌드 초안이 아는 클립 하나다(Docs/Design/AnimationBlend 10.3.1절). 에셋을 열지 않고 계산하도록
// 필요한 값만 갖는다.
struct AnimationBlendDraftClip {
    AssetId asset{};
    // AnimationClipLength(초)다. 0은 프레임이 하나뿐인 클립이다. 로드하지 못했으면 음수이고, 그
    // 클립의 가산 종류는 비교하지 않는다.
    double length = -1.0;
    float rateScale = 1.0f;
    AdditiveType additiveType = AdditiveType::None;
};

} // namespace rocks
