#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 고정하는 본을 어디에 놓는지다(Docs/Design/PoseRetarget 4.3절 — UE EPinBoneTranslationMode).
// "뼈"는 메시의 축으로 본 부모에서 본까지의 벡터다.
ROCKS_ENUM()
enum class PinTranslationMode : uint8 {
    // from의 자리다.
    Position,
    // 리타깃 pose에서 from에 붙어 있던 자리다.
    PositionWithOffset,
    // 부모에서 from의 뼈만큼 떨어진 곳이다.
    BoneVector,
    // BoneVector에 리타깃 pose에서 두 뼈의 길이가 다른 만큼을 더한다.
    BoneVectorAddLength,
    // BoneVector에 리타깃 pose에서 두 뼈의 길이의 비율을 곱한다.
    BoneVectorScaleLength,
};

} // namespace rocks
