#pragma once

#include "SoundMeter.h"
#include "SoundOscilloscope.h"
#include "SoundSpectrum.h"

namespace rocks::editor {

// 소리 하나를 여러 분석기로 재는 묶음이다(Docs/Design/AudioSystem 3.60c.6절 — UE
// AudioWidgets::FAudioAnalyzerRack). 소리는 SoundAnalyzerFeed가 넣고 화면은 Revision이 바뀌면
// 다시 그린다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)analyzers.Reset(2, 48000);
//   analyzers.Process(channels, frames);
//   if (analyzers.Revision() != shown) { ... analyzers.Meter().Levels() ... }
class SoundAnalyzers final {
public:
    explicit SoundAnalyzers(Allocator& allocator) noexcept;

    // 무음에서 다시 시작한다. 오류: 할당 실패(이때 어느 분석기에도 채널이 없다).
    Result<void> Reset(uint32 channels, uint32 sampleRate) noexcept;
    // 보일 것이 없는 상태로 돌아간다(소리가 끝난 뒤).
    void Clear() noexcept;
    // samples는 Reset에 준 채널 수만큼이다. 유한하지 않은 표본은 0으로 바꾼다.
    void Process(float* const* samples, uint32 frames) noexcept;
    void SetScopeSettings(const SoundOscilloscopeSettings& settings) noexcept;
    // Spectrum을 계산할지다(기본 참). 가장 무거운 계산이라 보이지 않으면 끈다. 바뀌면 Spectrum은
    // 무음에서 다시 시작한다.
    void SetAnalyzesSpectrum(bool analyzes) noexcept;

    uint32 Channels() const noexcept {
        return channels_;
    }

    // 모든 분석기가 바닥까지 내려왔는지다.
    bool IsSilent() const noexcept;

    // 보이는 값이 바뀔 때마다 오른다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    const SoundMeter& Meter() const noexcept {
        return meter_;
    }

    const SoundOscilloscope& Oscilloscope() const noexcept {
        return oscilloscope_;
    }

    const SoundSpectrum& Spectrum() const noexcept {
        return spectrum_;
    }

private:
    SoundMeter meter_;
    SoundOscilloscope oscilloscope_;
    SoundSpectrum spectrum_;
    bool analyzesSpectrum_ = true;
    uint32 channels_ = 0;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
