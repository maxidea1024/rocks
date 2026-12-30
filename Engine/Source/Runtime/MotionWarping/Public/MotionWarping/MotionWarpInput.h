#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionRange.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <MotionWarping/MotionWarpAnimation.h>

namespace rocks {

// 한 번의 진행에서 재생 하나의 root motion을 고치는 데 드는 것이다.
struct MotionWarpInput {
    const MotionWarpAnimation& animation;
    // 이번 진행에서 지나간 범위다. 지나간 순서다.
    Span<const AnimationCompositionRange> ranges;
    // 움직이기 직전의 World 변환이다. actor는 메시가 붙은 Actor의 root다.
    Transform component;
    Transform actor;
    // 높이의 방향이다(World, 단위 벡터).
    Vec3d up = Vec3d(0.0, 0.0, 1.0);
    // 거짓이면 이 이동은 높이 방향의 움직임을 쓰지 않는다(걷기, 떨어짐). 모든 구간을 ignoreHeight로
    // 계산한다.
    bool appliesHeight = true;
    // 이동을 목표에 맞추지 않은 부분에 곱하는 배율이다(Character::RootMotionTranslationScale).
    double translationScale = 1.0;
};

} // namespace rocks
