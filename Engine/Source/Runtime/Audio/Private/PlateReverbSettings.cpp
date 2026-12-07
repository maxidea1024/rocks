#include <Audio/PlateReverbSettings.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 리버브 효과 값 → plate 설정 변환이다(Docs/Design/AudioSystem 3.47.5절 — UE
// AudioMixerSubmixEffectReverb.cpp SetParameters·Init의 DecayCurve,
// ReverbFast·EarlyReflectionsFast· LateReflectionsFast ClampSettings).
namespace rocks::audio {

namespace {

// UE 감쇠 곡선 키(시간 s, decay)다(FSubmixEffectReverb::Init — 선형 보간).
struct DecayKey {
    float time;
    float value;
};

constexpr DecayKey DecayKeys[] = {{0.0f, 0.99f},  {2.0f, 0.45f},   {5.0f, 0.15f},   {10.0f, 0.1f},
                                  {18.0f, 0.01f}, {19.0f, 0.002f}, {20.0f, 0.0001f}};
constexpr uint32 DecayKeyCount = sizeof(DecayKeys) / sizeof(DecayKeys[0]);

// early 상한·하한(UE FEarlyReflectionsFast Min/Max)이다.
constexpr float EarlyMaxGain = 0.9999f;
constexpr float EarlyMaxPreDelayMs = 1000.0f;
constexpr float EarlyMaxBandwidth = 0.99999f;
constexpr float EarlyMinDecay = 0.0001f;
constexpr float EarlyMaxAbsorption = 0.99999f;
// late 상한·하한(UE FLateReflectionsFast Min/Max)이다.
constexpr float LateMaxDelayMs = 2000.0f;
constexpr float LateMaxGainDb = 0.0f;
constexpr float LateMaxBandwidth = 0.99999f;
constexpr float LateMaxDampening = 0.99999f;
constexpr float LateMaxDiffusion = 0.99999f;
constexpr float LateMinDecay = 0.0001f;
// dB 변환 하한(UE ConvertToDecibels 기본 UE_SMALL_NUMBER)이다.
constexpr float DecibelFloor = 1.0e-8f;
constexpr float SettingsDecibelScale = 20.0f;
constexpr float SettingsDecibelBase = 10.0f;
// early decay·absorption은 SetParameters가 새로 만든 설정의 기본값이다(Init의 0.9는 덮인다).
constexpr float EarlyDecayFromSettings = 0.5f;
constexpr float EarlyAbsorptionFromSettings = 0.7f;

// UE GetMappedRangeValueClamped: 입력 범위 비율을 [0, 1]로 자른 뒤 출력 범위로 Lerp한다.
float MapClamped(float inLow, float inHigh, float outLow, float outHigh, float value) noexcept {
    const float divisor = inHigh - inLow;
    const float percent =
        divisor == 0.0f ? (value >= inHigh ? 1.0f : 0.0f) : (value - inLow) / divisor;
    const float alpha = math::Clamp(percent, 0.0f, 1.0f);
    return outLow + alpha * (outHigh - outLow);
}

} // namespace

float ReverbDecayForTime(float decayTimeSeconds) noexcept {
    if (decayTimeSeconds <= DecayKeys[0].time) {
        return DecayKeys[0].value;
    }

    for (uint32 index = 1; index < DecayKeyCount; ++index) {
        if (decayTimeSeconds < DecayKeys[index].time) {
            const DecayKey& first = DecayKeys[index - 1];
            const DecayKey& second = DecayKeys[index];
            const float alpha = (decayTimeSeconds - first.time) / (second.time - first.time);
            return first.value + alpha * (second.value - first.value);
        }
    }

    return DecayKeys[DecayKeyCount - 1].value;
}

PlateReverbSettings MakePlateReverbSettings(const ReverbEffectParams& params) noexcept {
    PlateReverbSettings settings;
    settings.enableEarly = !params.bypassEarlyReflections;
    settings.enableLate = !params.bypassLateReflections;
    settings.quad = params.quad;

    EarlyReflectionSettings& early = settings.early;
    early.gain = MapClamped(0.0f, MaxReverbReflectionsGain, 0.0f, 1.0f, params.reflectionsGain);
    early.preDelayMs =
        MapClamped(0.0f, MaxReverbReflectionsDelay, 0.0f, 300.0f, params.reflectionsDelay);
    early.bandwidth = MapClamped(0.0f, 1.0f, 0.0f, 1.0f, 1.0f - params.gainHf);
    early.decay = EarlyDecayFromSettings;
    early.absorption = EarlyAbsorptionFromSettings;

    LateReflectionSettings& late = settings.late;
    late.lateDelayMs = MapClamped(0.0f, MaxReverbLateDelay, 0.0f, 100.0f, params.lateDelay);
    const float lateGain = MapClamped(0.0f, 1.0f, 0.0f, 1.0f, params.gain);
    late.bandwidth = MapClamped(0.0f, 1.0f, 0.1f, 0.6f, params.airAbsorptionGainHf);
    late.diffusion = MapClamped(0.05f, 1.0f, 0.0f, 0.95f, params.diffusion);
    late.dampening = MapClamped(0.05f, 1.95f, 0.0f, 0.999f, params.decayHfRatio);
    late.density = MapClamped(0.0f, 0.95f, 0.06f, 1.0f, params.density);
    late.decay = ReverbDecayForTime(params.decayTime);
    // UE ConvertToDecibels = 20·LogX(10, max(x, floor)).
    late.lateGainDb =
        SettingsDecibelScale * (platform::PlatformMath::Log(math::Max(lateGain, DecibelFloor)) /
                                platform::PlatformMath::Log(SettingsDecibelBase));

    // UE ClampSettings(early·late).
    early.gain = math::Clamp(early.gain, 0.0f, EarlyMaxGain);
    early.preDelayMs = math::Clamp(early.preDelayMs, 0.0f, EarlyMaxPreDelayMs);
    early.bandwidth = math::Clamp(early.bandwidth, 0.0f, EarlyMaxBandwidth);
    early.decay = math::Clamp(early.decay, EarlyMinDecay, 1.0f);
    early.absorption = math::Clamp(early.absorption, 0.0f, EarlyMaxAbsorption);
    settings.late = ClampLateReflectionSettings(late);
    return settings;
}

LateReflectionSettings
ClampLateReflectionSettings(const LateReflectionSettings& settings) noexcept {
    LateReflectionSettings late = settings;
    late.lateDelayMs = math::Clamp(late.lateDelayMs, 0.0f, LateMaxDelayMs);
    late.lateGainDb = math::Min(late.lateGainDb, LateMaxGainDb);
    late.bandwidth = math::Clamp(late.bandwidth, 0.0f, LateMaxBandwidth);
    late.dampening = math::Clamp(late.dampening, 0.0f, LateMaxDampening);
    late.diffusion = math::Clamp(late.diffusion, 0.0f, LateMaxDiffusion);
    late.decay = math::Clamp(late.decay, LateMinDecay, 1.0f);
    late.density = math::Clamp(late.density, 0.0f, 1.0f);
    return late;
}

} // namespace rocks::audio
