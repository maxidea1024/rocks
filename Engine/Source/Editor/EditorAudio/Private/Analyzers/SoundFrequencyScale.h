#pragma once

#include "SoundSpectrum.h"

#include <Platform/PlatformMath.h>

namespace rocks::editor {

// 주파수의 자리다(0이 SpectrumMinHz, 1이 SpectrumMaxHz, 로그 간격). 표본율이 낮아 위쪽이 비어도
// 눈금은 그대로다.
inline float FrequencyPlace(float hertz) noexcept {
    return platform::PlatformMath::Log(hertz / SpectrumMinHz) /
           platform::PlatformMath::Log(SpectrumMaxHz / SpectrumMinHz);
}

} // namespace rocks::editor
