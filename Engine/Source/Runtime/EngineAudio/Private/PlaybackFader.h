#pragma once

#include "ValueRange.h"

#include <Audio/AudioMixerTypes.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <EngineAudio/AudioPlayback.h>

// 재생 페이드의 크기 곡선이다(Docs/Design/AudioSystem 3.63.7절, UE Audio::FVolumeFader). 음량 배수
// ramp와 따로 두고 곱한다. 시각은 재생 시계(RecordNow)의 mix frame이다.
namespace rocks::engine_audio_detail {

// 게임이 준 페이드 값이 쓸 수 있는 범위인지다(초는 유한한 0 이상, 크기는 [0, MaxVoiceGain]).
inline bool IsValidFade(const PlayFade& fade) noexcept {
    return IsFiniteInRange(fade.seconds, 0.0f, NumericLimits<float>::Max()) &&
           IsFiniteInRange(fade.level, 0.0f, audio::MaxVoiceGain) &&
           static_cast<uint8>(fade.curve) <= static_cast<uint8>(AudioFadeCurve::Sine);
}

struct PlaybackFader {
    float from = 1.0f;
    float target = 1.0f;
    uint64 startFrame = 0;
    uint32 frames = 0;
    AudioFadeCurve curve = AudioFadeCurve::Linear;

    // 바로 value로 둔다.
    void Set(float value) noexcept;
    // current에서 value까지 frame부터 length 동안 바꾼다.
    void StartFrom(float current, float value, uint64 frame, uint32 length,
                   AudioFadeCurve shape) noexcept;
    float At(uint64 frame) const noexcept;
    bool IsRamping(uint64 frame) const noexcept;
    bool IsRising(uint64 frame) const noexcept;
};

} // namespace rocks::engine_audio_detail
