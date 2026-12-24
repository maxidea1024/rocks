#pragma once

#include <Audio/EnvelopeDetector.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::editor {

// 채널 하나의 크기다(선형 진폭, 1이 0 dB).
struct SoundMeterLevel {
    float rms = 0.0f;
    // 바로 오르고 천천히 내려온다.
    float peak = 0.0f;
    // 최근의 가장 큰 값이다. MeterHoldMs 동안 머문 뒤 그때의 peak로 내려온다.
    float heldPeak = 0.0f;
    // 0 dB를 넘은 표본이 있었다. Reset까지 남는다.
    bool hasClipped = false;
};

inline constexpr float MeterResponseMs = 300.0f;
inline constexpr float MeterHoldMs = 4000.0f;

// 채널마다 소리의 크기를 잰다(Docs/Design/AudioSystem 3.60c.6절 — UE UMeterAnalyzer). 한
// 스레드에서만 쓴다.
//
// 사용 예:
//   (void)meter.Reset(2, 48000);
//   meter.Process(channels, frames);
//   const float left = meter.Levels()[0].rms;
class SoundMeter final {
public:
    explicit SoundMeter(Allocator& allocator) noexcept;

    // 무음에서 다시 시작한다. 오류: 할당 실패(이때 채널이 없다).
    Result<void> Reset(uint32 channels, uint32 sampleRate) noexcept;
    // 채널이 없는 상태로 돌아간다.
    void Clear() noexcept;
    // samples는 Reset에 준 채널 수만큼이다.
    void Process(const float* const* samples, uint32 frames) noexcept;

    Span<const SoundMeterLevel> Levels() const noexcept {
        return levels_.View();
    }

private:
    struct Channel {
        audio::EnvelopeState rms{};
        audio::EnvelopeState peak{};
        uint32 heldFrames = 0;
    };

    audio::EnvelopeDetector rms_{};
    audio::EnvelopeDetector peak_{};
    uint32 holdFrames_ = 0;
    Array<Channel> channels_;
    Array<SoundMeterLevel> levels_;
};

} // namespace rocks::editor
