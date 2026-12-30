#pragma once

#include <Audio/Decibels.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

// 분석기 그림의 dB 눈금이다. 바닥에서 꼭대기까지를 0에서 1로 옮긴다.
struct SoundLevelScale {
    float bottomDb = -60.0f;
    float topDb = 0.0f;

    // dB의 자리다(0이 바닥). 범위 밖은 자른다.
    float FromDecibels(float decibels) const noexcept {
        return math::Clamp((decibels - bottomDb) / (topDb - bottomDb), 0.0f, 1.0f);
    }

    // 선형 진폭의 자리다.
    float FromLinear(float level) const noexcept {
        return FromDecibels(audio::LinearToDecibels(level, audio::DecibelsToLinear(bottomDb)));
    }
};

} // namespace rocks::editor
