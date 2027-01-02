#pragma once

#include <Attenuation/ShapeAttenuationSettings.h>

namespace rocks {

// GameplayWorldSubsystem::PlayHapticAt의 선택이다(UE SpawnForceFeedbackAtLocation의 인자 —
// Docs/Design/InputActions 10.6절).
//
// 사용 예(멀리까지 퍼지는 폭발):
//   (void)gameplay->PlayHapticAt(blast, place, {.intensity = 0.8f, .attenuation = &wide});
struct WorldHapticOptions {
    // 멈출 때까지 되풀이한다.
    bool looping = false;
    // 참이면 World의 시간 배율을 무시한다.
    bool ignoreTimeDilation = false;
    // 효과의 세기에 곱한다. 0 이상이다.
    float intensity = 1.0f;
    // 재생을 시작할 시각(초)이다.
    float startTime = 0.0f;
    // null이면 거리와 상관없이 같은 세기다. 사본을 쓰므로 부르는 동안만 살아 있으면 된다.
    const ShapeAttenuationSettings* attenuation = nullptr;
};

} // namespace rocks
