#pragma once

#include <Base/Types.h>

namespace rocks {

// 본 하나의 마스크 가중이다(Docs/Design/AnimationRuntime 7.9.1절, UE FPerBoneBlendWeight).
// sourceIndex는 섞을 pose 번호이고, 가중 0인 본도 번호는 0이다.
struct BoneMaskWeight {
    int32 sourceIndex = 0;
    float weight = 0.0f;
};

} // namespace rocks
