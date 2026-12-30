#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 재생 페이드의 곡선이다(Docs/Design/AudioSystem 3.63.7절, UE EAudioFaderCurve). t는 페이드의
// 진행 [0, 1]이다.
ROCKS_ENUM(ScriptType)
enum class AudioFadeCurve : uint8 {
    // 고르게 바꾼다.
    Linear = 0,
    // dB로 고르게 바꾼다. −80 dB 아래는 −80 dB로 본다.
    Logarithmic = 1,
    // 처음과 끝이 완만하다: 0.5·sin(πt − π/2) + 0.5.
    SCurve = 2,
    // 처음이 빠르다: sin(πt/2).
    Sine = 3,
};

} // namespace rocks
