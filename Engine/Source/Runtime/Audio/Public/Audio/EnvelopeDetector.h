#pragma once

#include <Base/Types.h>

// 엔벌로프 감지기다(Docs/Design/AudioSystem 3.57.39절 — UE
// FEnvelopeFollower·FInlineEnvelopeFollower 식). DynamicsProcessor·SoundGraph Envelope
// Follower·Dynamic Filter가 함께 쓴다.
//
// - 감지: Peak |x|, MeanSquared y = β·x² + α·y(α = exp(−1000 ÷ (rate × 창 ms)), β = 1 − α),
//   RootMeanSquared √MS.
// - 평활: 올라갈 때 attack, 내려갈 때 release 계수 c로 e = c·(e − d) + d. c = exp(−1000·T ÷ (ms ×
//   rate)), T는 analog 1.00239343·digital 4.60517019(UE), 0 ms 이하는 0(즉시).
//
// 사용 예:
//   const EnvelopeDetector detector = MakeEnvelopeDetector(48000, 10.0f, 100.0f,
//                                                          EnvelopePeakMode::Peak, true);
//   EnvelopeState state;
//   for (const float sample : block) { envelope = NextEnvelope(detector, state, sample); }
//
// 할당하지 않는다. 계수는 불변 값이고 상태는 채널마다 하나다.
namespace rocks::audio {

// 엔벌로프 감지 방식이다(UE EPeakMode — 순서도 같다).
enum class EnvelopePeakMode : uint8 {
    Peak,
    MeanSquared,
    RootMeanSquared
};

// MS 분석 창의 기본 길이(ms — UE AnalysisWindowMsec)다.
inline constexpr float DefaultEnvelopeWindowMs = 5.0f;

struct EnvelopeDetector {
    float attack = 0.0f;
    float release = 0.0f;
    float windowAlpha = 0.0f;
    float windowBeta = 1.0f;
    EnvelopePeakMode mode = EnvelopePeakMode::Peak;
};

struct EnvelopeState {
    float envelope = 0.0f;
    float meanSquare = 0.0f;
};

// 시간(ms) → 평활 계수다(0 이하는 0).
ROCKS_AUDIO_API float EnvelopeTimeCoefficient(float milliseconds, uint32 sampleRate,
                                              bool analog) noexcept;

ROCKS_AUDIO_API EnvelopeDetector
MakeEnvelopeDetector(uint32 sampleRate, float attackMs, float releaseMs, EnvelopePeakMode mode,
                     bool analog, float windowMs = DefaultEnvelopeWindowMs) noexcept;

// 감지 값 하나를 넣고 새 엔벌로프를 돌려준다.
inline float NextEnvelope(const EnvelopeDetector& detector, EnvelopeState& state,
                          float key) noexcept;

} // namespace rocks::audio

#include <Platform/PlatformMath.h>

namespace rocks::audio {

inline float NextEnvelope(const EnvelopeDetector& detector, EnvelopeState& state,
                          float key) noexcept {
    float detected = key < 0.0f ? -key : key;
    if (detector.mode != EnvelopePeakMode::Peak) {
        state.meanSquare =
            detector.windowBeta * (key * key) + detector.windowAlpha * state.meanSquare;
        detected = detector.mode == EnvelopePeakMode::MeanSquared
                       ? state.meanSquare
                       : platform::PlatformMath::Sqrt(state.meanSquare);
    }

    const float coefficient = state.envelope <= detected ? detector.attack : detector.release;
    state.envelope = coefficient * (state.envelope - detected) + detected;
    return state.envelope;
}

} // namespace rocks::audio
