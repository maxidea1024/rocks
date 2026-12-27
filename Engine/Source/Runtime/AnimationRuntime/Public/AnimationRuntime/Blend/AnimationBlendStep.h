#pragma once

#include <Core/Math/Vector2.h>

namespace rocks {

// AnimationBlendPlayer::Advance의 인자다.
struct AnimationBlendStep {
    // 축 값이다(축이 하나면 y는 쓰지 않는다). 범위 밖이어도 된다.
    Vec2d input;
    // 흐른 시간(초)이다. 0 이상이다. 입력과 가중의 완화는 늘 이 시간만큼 진행한다.
    double deltaSeconds = 0.0;
    // 재생 배율이다. 음수면 거꾸로 재생하고, 0이면 재생 위치만 멈춘다.
    float playRate = 1.0f;
    // 거짓이면 끝에서 멈춘다. AnimationBlendData::loop는 애니메이션 그래프의 기본값이고 재생기는
    // 보지 않는다.
    bool loop = true;
};

} // namespace rocks
