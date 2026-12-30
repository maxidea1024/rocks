#pragma once

#include <Audio/AudioEffect.h>

// plate 리버브 내부 설정과 리버브 효과 값의 변환이다(Docs/Design/AudioSystem 3.47.5절 — UE
// FPlateReverbFastSettings·FEarlyReflectionsFastSettings·FLateReflectionsFastSettings와
// FSubmixEffectReverb::SetParameters).
namespace rocks::audio {

// early reflection 설정이다(UE FEarlyReflectionsFastSettings 기본값).
struct EarlyReflectionSettings {
    float gain = 1.0f;
    float preDelayMs = 0.0f;
    float bandwidth = 0.8f;
    float decay = 0.5f;
    float absorption = 0.7f;
};

// late reflection 설정이다(UE FLateReflectionsFastSettings 기본값).
struct LateReflectionSettings {
    float lateDelayMs = 0.0f;
    float lateGainDb = 0.0f;
    float bandwidth = 0.5f;
    float diffusion = 0.5f;
    float dampening = 0.5f;
    float decay = 0.5f;
    float density = 0.5f;
};

// 지연선 크기를 정하는 pre-delay 상한(ms)이다(생성 때만 — 3.57.42절). 기본값은 버스 리버브 값
// 범위로 닿는 최대(early reflectionsDelay ≤ 0.3 s → 300 ms, late lateDelay ≤ 0.1 s → 100 ms)이고,
// SoundGraph Plate Reverb는 late 2000 ms(UE FLateReflectionsFast 상한)를 쓴다. 설정의 pre-delay는
// 이 상한 이하여야 한다.
struct PlateReverbLimits {
    float earlyPreDelayMs = 300.0f;
    float latePreDelayMs = 100.0f;
};

struct PlateReverbSettings {
    EarlyReflectionSettings early;
    LateReflectionSettings late;
    bool enableEarly = true;
    bool enableLate = true;
    ReverbQuadBehavior quad = ReverbQuadBehavior::QuadMatched;
};

// 리버브 효과 값을 plate 설정으로 바꾼다(UE SetParameters 범위 사상·감쇠 곡선 뒤 ClampSettings).
// params는 ValidateAudioEffectParams를 통과한 값이어야 한다.
ROCKS_AUDIO_API PlateReverbSettings
MakePlateReverbSettings(const ReverbEffectParams& params) noexcept;

// late 설정을 UE FLateReflectionsFast::ClampSettings 범위로 자른다(delay [0, 2000] ms, gain ≤ 0 dB,
// bandwidth·diffusion·dampening [0, 0.99999], decay [0.0001, 1], density [0, 1]).
ROCKS_AUDIO_API LateReflectionSettings
ClampLateReflectionSettings(const LateReflectionSettings& settings) noexcept;

// UE 감쇠 곡선(decayTime s → late decay — 선형 키 일곱, 끝은 자른다)이다.
ROCKS_AUDIO_API float ReverbDecayForTime(float decayTimeSeconds) noexcept;

} // namespace rocks::audio
