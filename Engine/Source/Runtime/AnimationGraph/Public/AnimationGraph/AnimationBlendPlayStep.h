#pragma once

#include <AnimationGraph/AnimationSyncSettings.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 블렌드 재생 하나의 이번 갱신이다(AnimationUpdateContext::Play).
struct AnimationBlendPlayStep {
    // 축의 값이다. 축이 하나면 y는 쓰지 않는다. 유한해야 한다.
    Vec2 input;
    // 재생 배율이다. 음수면 거꾸로 간다. 유한해야 한다.
    float rate = 1.0f;
    // 처음 재생할 때의 위치다(0에서 1, 밖이면 자른다). 0이고 거꾸로 가면 끝에서 시작한다. 그 뒤에는
    // 읽지 않는다.
    float start = 0.0f;
    // 거짓이면 끝에서 멈춘다.
    bool loop = true;
    // 동기 그룹이다.
    AnimationSyncSettings sync;
};

} // namespace rocks
