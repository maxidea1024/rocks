#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Analyzers 탭의 분석기다(Docs/Design/AudioSystem 3.60c.6절).
enum class SoundAnalyzerKind : uint8 {
    Meter,
    Loudness,
    Oscilloscope,
    Vectorscope,
    Spectrum,
    Spectrogram
};

inline constexpr usize SoundAnalyzerKindCount = 6;

} // namespace rocks::editor
