#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 재생기가 슬롯 그룹 하나의 동작을 바로 바꾸며 부탁하는 관성
// 블렌드다(Docs/Design/AnimationComposition 7.4절).
struct AnimationCompositionInertialRequest {
    Name slotGroup;
    // 초이고 0 이상이다.
    float duration = 0.0f;
    // 메시의 스켈레톤에 있는 본별 블렌드 프로필이다. 비어 있으면 쓰지 않는다.
    Name boneProfile;
};

} // namespace rocks
