#pragma once

#include <Base/Types.h>

namespace rocks {

// 격자점 하나의 표본 가중이다(UE FEditorElement — Docs/Design/AnimationBlend 4.4절). 가중의 합은
// 1이고, 쓰지 않는 칸은 가중이 0이다.
struct AnimationBlendGridPoint {
    static constexpr uint32 SampleCount = 3;

    uint16 samples[SampleCount] = {};
    float weights[SampleCount] = {};
};

} // namespace rocks
