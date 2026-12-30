#pragma once

#include <Base/Types.h>
#include <IkRig/FullBodyIkRootBehavior.h>
#include <IkRig/FullBodyIkRootPrePull.h>

namespace rocks {

// SolveFullBodyIk가 푸는 정도다. 뜻과 범위와 기본값은 FullBodyIkSettings의 같은 이름과 같고, 범위를
// 벗어난 값은 잘라서 쓴다.
struct FullBodyIkTuning {
    // iterations와 subIterations의 상한이다.
    static constexpr int32 MaxIterations = 1000;

    int32 iterations = 20;
    int32 subIterations = 0;
    float massMultiplier = 1.0f;
    bool allowsStretch = false;
    FullBodyIkRootBehavior rootBehavior = FullBodyIkRootBehavior::PrePull;
    FullBodyIkRootPrePull rootPrePull;
    float pullChainAlpha = 1.0f;
    float maxAngle = 30.0f;
    float overRelaxation = 1.3f;
};

} // namespace rocks
