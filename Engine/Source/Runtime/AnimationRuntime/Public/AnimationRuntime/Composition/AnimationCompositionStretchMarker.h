#pragma once

namespace rocks {

// 시간 늘이기 커브를 구운 구간 하나의 시작이다(Docs/Design/AnimationComposition 5.5절). 구간은 다음
// 표식까지, 마지막 표식은 컴포지션 끝까지다.
struct AnimationCompositionStretchMarker {
    // 타임라인 위치(초)다. 첫 표식은 0이고 뒤로 갈수록 커진다.
    double position = 0.0;
    // 이 구간이 늘거나 주는 정도다(0–1). 가장 많이 바뀌는 구간이 1이고 0이면 배율과 상관없이 원래
    // 빠르기로 재생하려 한다.
    float strength = 0.0f;
};

} // namespace rocks
