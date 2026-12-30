#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

inline constexpr float MillisecondsPerSecond = 1000.0f;

// 시간 길이에 가장 가까운 frame 수다(적어도 1).
inline uint32 FramesOf(float milliseconds, uint32 sampleRate) noexcept {
    const float frames =
        math::Round(milliseconds / MillisecondsPerSecond * static_cast<float>(sampleRate));
    return frames > 1.0f ? static_cast<uint32>(frames) : 1u;
}

} // namespace rocks::editor
