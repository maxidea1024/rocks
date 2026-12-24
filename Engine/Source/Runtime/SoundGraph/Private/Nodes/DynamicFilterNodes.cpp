#include "OscillatorShapes.h"
#include "SoundNodeList.h"

#include <Audio/Biquad.h>
#include <Audio/Decibels.h>
#include <Audio/EnvelopeDetector.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// Dynamic Filter·Band Splitter 노드다(Docs/Design/AudioSystem 3.57.39절 f6b2 — UE
// FDynamicStateVariableFilter·FLinkwitzRileyBandSplitter, 결함 고침).
namespace rocks::soundgraph::nodes {

namespace {

// --- Dynamic Filter ---

enum class DynamicFilterType : int32 {
    Bell = 0,
    LowShelf = 1,
    HighShelf = 2
};

// 이득을 다시 정하는 간격(frame — UE)이다.
constexpr uint32 DynamicGainFrames = 64;
constexpr float DefaultDynamicFrequency = 1000.0f;
constexpr float MinDynamicFrequency = 20.0f;
constexpr float MaxDynamicQ = 50.0f;
// UE KINDA_SMALL_NUMBER·SMALL_NUMBER·MIN_VOLUME_DECIBELS다.
constexpr float DynamicKindaSmall = 1.0e-4f;
constexpr float DynamicSmall = 1.0e-8f;
constexpr float DynamicMinDecibels = -160.0f;
constexpr float DynamicMaxRatio = 100.0f;
constexpr float DynamicMaxKnee = 160.0f;
constexpr float DefaultDynamicThreshold = -12.0f;
constexpr float DefaultDynamicRatio = 4.0f;
constexpr float DefaultDynamicKnee = 12.0f;
constexpr float DefaultDynamicRange = -60.0f;
constexpr double DefaultDynamicAttack = 0.01;
constexpr double DefaultDynamicRelease = 0.1;
constexpr double DynamicMillisecondsPerSecond = 1000.0;
constexpr int32 LastDynamicType = static_cast<int32>(DynamicFilterType::HighShelf);
constexpr int32 LastDynamicEnvelopeMode =
    static_cast<int32>(audio::EnvelopePeakMode::RootMeanSquared);

// SVF 계수·상태다(UE FSVFVars·FSVFState — Cytomic TPT).
struct DynamicSvfVars {
    float g = 0.0f;
    float k = 1.0f;
    float a1 = 1.0f;
    float a2 = 0.0f;
    float a3 = 0.0f;
};

struct DynamicSvfState {
    float z1 = 0.0f;
    float z2 = 0.0f;
    float v1 = 0.0f;
    float v2 = 0.0f;

    void Process(const DynamicSvfVars& vars, float input) noexcept {
        const float v3 = input - z2;
        v1 = vars.a1 * z1 + vars.a2 * v3;
        v2 = z2 + vars.a2 * z1 + vars.a3 * v3;
        z1 = 2.0f * v1 - z1;
        z2 = 2.0f * v2 - z2;
    }
};

void SetSvfCoefficients(DynamicSvfVars& vars) noexcept {
    vars.a1 = 1.0f / (1.0f + vars.g * (vars.g + vars.k));
    vars.a2 = vars.g * vars.a1;
    vars.a3 = vars.g * vars.a2;
}

struct DynamicFilterState {
    DynamicSvfState key;
    DynamicSvfState filter;
    audio::EnvelopeState envelope;
};

// 입력 핀 번호다(사이드체인 변형은 1이 Sidechain이고 뒤가 하나씩 밀린다).
struct DynamicPins {
    uint32 sidechain;
    uint32 type;
    uint32 frequency;
    uint32 q;
    uint32 threshold;
    uint32 ratio;
    uint32 knee;
    uint32 range;
    uint32 gain;
    uint32 attack;
    uint32 release;
    uint32 mode;
    uint32 analog;
};

DynamicPins DynamicPinsFor(bool sidechain) noexcept {
    const uint32 first = sidechain ? 2u : 1u;
    return DynamicPins{1,         first,     first + 1, first + 2, first + 3,  first + 4, first + 5,
                       first + 6, first + 7, first + 8, first + 9, first + 10, first + 11};
}

Result<void> DescribeDynamicFilter(const SoundNodeSettings& settings,
                                   SoundNodeLayout& layout) noexcept {
    if (settings.ints[0] < 0 || settings.ints[0] > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Audio", SoundPinType::Audio);
    if (settings.ints[0] != 0) {
        layout.AddInput("Sidechain", SoundPinType::Audio);
    }

    layout.AddInput("FilterType", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(DynamicFilterType::Bell)));
    layout.AddInput("Frequency", SoundPinType::Float, SoundValue::Float(DefaultDynamicFrequency));
    layout.AddInput("Q", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Threshold dB", SoundPinType::Float,
                    SoundValue::Float(DefaultDynamicThreshold));
    layout.AddInput("Ratio", SoundPinType::Float, SoundValue::Float(DefaultDynamicRatio));
    layout.AddInput("Knee", SoundPinType::Float, SoundValue::Float(DefaultDynamicKnee));
    layout.AddInput("Range", SoundPinType::Float, SoundValue::Float(DefaultDynamicRange));
    layout.AddInput("Gain", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("AttackTime", SoundPinType::Time, SoundValue::Time(DefaultDynamicAttack));
    layout.AddInput("ReleaseTime", SoundPinType::Time, SoundValue::Time(DefaultDynamicRelease));
    layout.AddInput("EnvelopeMode", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(audio::EnvelopePeakMode::MeanSquared)));
    layout.AddInput("AnalogMode", SoundPinType::Bool, SoundValue::Bool(true));
    // 문서 핀 키는 노드 안에서 유일하다(UE는 입출력 모두 "Audio").
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize DynamicFilterStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(DynamicFilterState);
}

void InitDynamicFilter(void* state, const SoundNodeSettings&,
                       const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<DynamicFilterState>(state);
}

float ClampDynamic(float value, float low, float high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

// UE CalcGain: knee 두 점 선형(Lagrange), 0.5 × dB(제곱근 이득).
float DynamicGain(float envelope, float threshold, float slope, float halfKnee, float range,
                  float gainDb) noexcept {
    const float level = audio::LinearToDecibels(envelope, DynamicSmall);
    float dynamic = 0.0f;
    if (level > threshold - halfKnee) {
        float localSlope = slope;
        if (halfKnee > 0.0f && level < threshold + halfKnee) {
            const float x0 = threshold - halfKnee;
            const float x1 = threshold + halfKnee < 0.0f ? threshold + halfKnee : 0.0f;
            float span = x1 - x0;
            span = (span < 0.0f ? -span : span) < DynamicSmall ? DynamicSmall : span;
            localSlope = slope * (level - x0) / span;
        }

        dynamic = localSlope * (threshold - level);
        dynamic = dynamic < 0.0f ? dynamic : 0.0f;
        const float limit = range < 0.0f ? range : -range;
        dynamic = dynamic > limit ? dynamic : limit;
        const float sign = range > 0.0f ? -1.0f : (range < 0.0f ? 1.0f : 0.0f);
        dynamic *= sign;
    }

    return audio::DecibelsToLinear(0.5f * (gainDb + dynamic));
}

void ExecuteDynamicFilter(void* state, const SoundNodeContext& context) noexcept {
    DynamicFilterState& dynamic = *static_cast<DynamicFilterState*>(state);
    const bool sidechain = context.settings->ints[0] != 0;
    const DynamicPins pins = DynamicPinsFor(sidechain);
    const auto rate = static_cast<float>(context.environment->mixRate);
    int32 type = context.IntIn(pins.type);
    type = type < 0 ? 0 : (type > LastDynamicType ? LastDynamicType : type);
    // G는 블록마다 계산한다(UE는 기본 주파수와 같으면 계산하지 않아 통과만 한다 — 고침).
    const float frequency =
        ClampDynamic(context.FloatIn(pins.frequency), MinDynamicFrequency, rate * 0.5f - 1.0f);
    DynamicSvfVars key;
    key.g = static_cast<float>(platform::PlatformMath::Tan(OscPi * frequency / rate));
    key.k = 1.0f / ClampDynamic(context.FloatIn(pins.q), DynamicKindaSmall, MaxDynamicQ);
    SetSvfCoefficients(key);
    const float threshold = ClampDynamic(context.FloatIn(pins.threshold), DynamicMinDecibels, 0.0f);
    const float ratio =
        ClampDynamic(context.FloatIn(pins.ratio), 1.0f + DynamicKindaSmall, DynamicMaxRatio);
    const float slope = 1.0f - 1.0f / ratio;
    const float halfKnee = ClampDynamic(context.FloatIn(pins.knee), 0.0f, DynamicMaxKnee) * 0.5f;
    const float range =
        ClampDynamic(context.FloatIn(pins.range), DynamicMinDecibels, -DynamicMinDecibels);
    const float gainDb =
        ClampDynamic(context.FloatIn(pins.gain), DynamicMinDecibels, -DynamicMinDecibels);
    int32 mode = context.IntIn(pins.mode);
    mode = mode < 0 ? 0 : (mode > LastDynamicEnvelopeMode ? LastDynamicEnvelopeMode : mode);
    const audio::EnvelopeDetector detector = audio::MakeEnvelopeDetector(
        context.environment->mixRate,
        static_cast<float>(context.TimeIn(pins.attack) * DynamicMillisecondsPerSecond),
        static_cast<float>(context.TimeIn(pins.release) * DynamicMillisecondsPerSecond),
        static_cast<audio::EnvelopePeakMode>(mode), context.BoolIn(pins.analog));
    const float* in = context.AudioIn(0);
    const float* keyInput = sidechain ? context.AudioIn(pins.sidechain) : in;
    float* out = context.AudioOut(0);
    for (uint32 start = 0; start < context.frames; start += DynamicGainFrames) {
        const uint32 end =
            start + DynamicGainFrames < context.frames ? start + DynamicGainFrames : context.frames;
        float envelope = dynamic.envelope.envelope;
        for (uint32 frame = start; frame < end; ++frame) {
            dynamic.key.Process(key, keyInput[frame]);
            const float detected = type == static_cast<int32>(DynamicFilterType::Bell)
                                       ? dynamic.key.v1
                                       : (type == static_cast<int32>(DynamicFilterType::LowShelf)
                                              ? dynamic.key.v2
                                              : key.k * dynamic.key.v1 - dynamic.key.v2);
            envelope = audio::NextEnvelope(detector, dynamic.envelope, detected);
        }

        // 출력 필터(UE UpdatePostFilterVariables).
        const float a0 =
            ClampDynamic(DynamicGain(envelope, threshold, slope, halfKnee, range, gainDb),
                         DynamicKindaSmall, NumericLimits<float>::Max());
        DynamicSvfVars output;
        float m0 = 1.0f;
        float m1 = 0.0f;
        float m2 = 0.0f;
        if (type == static_cast<int32>(DynamicFilterType::Bell)) {
            output.g = key.g;
            output.k = key.k / a0;
            m1 = output.k * (a0 * a0 - 1.0f);
        } else {
            output.k = key.k;
            if (type == static_cast<int32>(DynamicFilterType::LowShelf)) {
                output.g = key.g / platform::PlatformMath::Sqrt(a0);
                m1 = output.k * (a0 - 1.0f);
                m2 = a0 * a0 - 1.0f;
            } else {
                // High Shelf는 G·√A0다(Cytomic). UE는 Low Shelf와 같은 G/√A0를 써서 shelf가 아닌
                // 혹이 생긴다(감쇠 때 1 kHz에서 키움 — 고침).
                output.g = key.g * platform::PlatformMath::Sqrt(a0);
                m0 = a0 * a0;
                m1 = output.k * (1.0f - a0) * a0;
                m2 = 1.0f - a0 * a0;
            }
        }

        SetSvfCoefficients(output);
        for (uint32 frame = start; frame < end; ++frame) {
            dynamic.filter.Process(output, in[frame]);
            out[frame] = m0 * in[frame] + m1 * dynamic.filter.v1 + m2 * dynamic.filter.v2;
        }
    }
}

// --- Band Splitter(Linkwitz-Riley) ---

constexpr uint32 MinSplitterBands = 2;
constexpr uint32 MaxSplitterBands = 5;
constexpr uint32 MaxSplitterChannels = 2;
// 띠마다 필터 수 상한(띠 0: LP + 보정 N − 2개)과 필터당 biquad 단 상한(Eight Pole)이다.
constexpr uint32 MaxSplitterFilters = MaxSplitterBands - 1;
constexpr uint32 MaxSplitterStages = 4;
constexpr int32 DefaultSplitterOrder = 1;
constexpr float SplitterCrossoverStep = 500.0f;
// 교차 주파수 범위(UE [min(20, 0.475·rate), 0.475·rate])다.
constexpr float SplitterMinCrossover = 20.0f;
constexpr float SplitterMaxRateRatio = 0.475f;
// 단 수(1–4)별 단 Q다 — Linkwitz-Riley 2N = N차 Butterworth 제곱(LR2: 1차² = Q 0.5, LR4: Q 1/√2 둘,
// LR6: 1차² + Q 1 둘, LR8: Q 0.5412 둘 + 1.3066 둘). UE는 모든 단에 같은 Q(10^((3n − 6)/n ÷ 20)를
// Butterworth 식 √2로 나눈 값)를 써서 Six·Eight Pole 띠 합이 평평하지 않다(+2.6 dB — 고침).
constexpr double SplitterStageQ[MaxSplitterStages][MaxSplitterStages] = {
    {0.5, 0.0, 0.0, 0.0},
    {0.70710678118654752, 0.70710678118654752, 0.0, 0.0},
    {0.5, 1.0, 1.0, 0.0},
    {0.54119610014619698, 0.54119610014619698, 1.30656296487637652, 1.30656296487637652}};

constexpr StringView SplitterMonoInputs[] = {"In"};
constexpr StringView SplitterStereoInputs[] = {"In L", "In R"};
constexpr StringView SplitterCrossoverNames[MaxSplitterBands - 1] = {"Crossover 0", "Crossover 1",
                                                                     "Crossover 2", "Crossover 3"};
constexpr StringView SplitterMonoOutputs[MaxSplitterBands] = {
    "Band 0 Out", "Band 1 Out", "Band 2 Out", "Band 3 Out", "Band 4 Out"};
constexpr StringView SplitterStereoOutputs[MaxSplitterBands][MaxSplitterChannels] = {
    {"Band 0 L", "Band 0 R"},
    {"Band 1 L", "Band 1 R"},
    {"Band 2 L", "Band 2 R"},
    {"Band 3 L", "Band 3 R"},
    {"Band 4 L", "Band 4 R"}};

// 교차 필터 하나다. 보정 필터는 같은 교차의 LP 단(stages)과 HP 단(highStages)을 병렬로 거쳐
// 더한다(홀수 단이면 HP를 뺀다) — 그 교차의 띠 합과 같은 정확한 allpass다. UE는 AllPass biquad를
// 같은 Q로 쌓아 위상이 맞지 않는다(네 띠 800 Hz에서 띠 합 −3 dB — 고침).
struct SplitterFilter {
    bool high = false;
    bool compensation = false;
    uint32 crossover = 0;
    audio::Biquad stages[MaxSplitterStages];
    audio::Biquad highStages[MaxSplitterStages];
};

struct BandSplitterState {
    SplitterFilter filters[MaxSplitterBands][MaxSplitterFilters];
    uint32 filterCount[MaxSplitterBands] = {};
    float crossovers[MaxSplitterBands - 1] = {};
    int32 order = -1;
    bool compensate = false;
    float shared[MaxSplitterChannels][SoundGraphBlockFrames] = {};
    float scratch[MaxSplitterChannels][SoundGraphBlockFrames] = {};
};

uint32 SplitterBands(const SoundNodeSettings& settings) noexcept {
    return static_cast<uint32>(settings.ints[0]);
}

uint32 SplitterChannels(const SoundNodeSettings& settings) noexcept {
    return static_cast<uint32>(settings.ints[1]);
}

Result<void> DescribeBandSplitter(const SoundNodeSettings& settings,
                                  SoundNodeLayout& layout) noexcept {
    const uint32 bands = SplitterBands(settings);
    const uint32 channels = SplitterChannels(settings);
    if (bands < MinSplitterBands || bands > MaxSplitterBands || channels < 1 ||
        channels > MaxSplitterChannels) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        layout.AddInput(channels == 1 ? SplitterMonoInputs[0] : SplitterStereoInputs[channel],
                        SoundPinType::Audio);
    }

    layout.AddInput("Filter Order", SoundPinType::Int, SoundValue::Int(DefaultSplitterOrder));
    layout.AddInput("Phase Compensate", SoundPinType::Bool, SoundValue::Bool(true));
    for (uint32 crossover = 0; crossover + 1 < bands; ++crossover) {
        layout.AddInput(
            SplitterCrossoverNames[crossover], SoundPinType::Float,
            SoundValue::Float(SplitterCrossoverStep * static_cast<float>(crossover + 1)));
    }

    for (uint32 band = 0; band < bands; ++band) {
        for (uint32 channel = 0; channel < channels; ++channel) {
            layout.AddOutput(channels == 1 ? SplitterMonoOutputs[band]
                                           : SplitterStereoOutputs[band][channel],
                             SoundPinType::Audio);
        }
    }

    return Result<void>::Success();
}

usize BandSplitterStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(BandSplitterState);
}

void InitBandSplitter(void* state, const SoundNodeSettings& settings,
                      const SoundNodeEnvironment&) noexcept {
    BandSplitterState& splitter = *ConstructAt<BandSplitterState>(state);
    for (auto& band : splitter.filters) {
        for (SplitterFilter& filter : band) {
            for (uint32 stage = 0; stage < MaxSplitterStages; ++stage) {
                filter.stages[stage] = audio::Biquad(SplitterChannels(settings));
                filter.highStages[stage] = audio::Biquad(SplitterChannels(settings));
            }
        }
    }
}

// Butterworth 단 하나의 계수다(UE Butterworth 식 — λ = 1/tan(πf/fs)(저역)·tan(πf/fs)(고역), 감쇠
// 항 λ/Q). Q를 직접 받아 대역폭 왕복(UE ω/sin ω 왜곡)이 없다.
audio::BiquadCoefficients SplitterStage(bool high, uint32 rate, float frequency,
                                        double q) noexcept {
    const double tangent = platform::PlatformMath::Tan(OscPi * frequency / rate);
    const double lambda = high ? tangent : 1.0 / tangent;
    const double damping = lambda / q;
    const double squared = lambda * lambda;
    const double n0 = 1.0 / (1.0 + damping + squared);
    audio::BiquadCoefficients coefficients;
    coefficients.b0 = static_cast<float>(n0);
    coefficients.b1 = static_cast<float>(high ? -2.0 * n0 : 2.0 * n0);
    coefficients.b2 = static_cast<float>(n0);
    coefficients.a1 =
        static_cast<float>(high ? 2.0 * n0 * (squared - 1.0) : 2.0 * n0 * (1.0 - squared));
    coefficients.a2 = static_cast<float>(n0 * (1.0 - damping + squared));
    return coefficients;
}

// 띠별 필터 목록(UE 배치 — 보정 끄면 band 0은 LP만: UE 결함 고침)을 다시 만든다.
void BuildSplitterFilters(BandSplitterState& splitter, uint32 bands, bool compensate) noexcept {
    const auto add = [&](uint32 band, bool high, uint32 crossover, bool compensation) noexcept {
        SplitterFilter& filter = splitter.filters[band][splitter.filterCount[band]++];
        filter.high = high;
        filter.compensation = compensation;
        filter.crossover = crossover;
        for (uint32 stage = 0; stage < MaxSplitterStages; ++stage) {
            filter.stages[stage].Reset();
            filter.highStages[stage].Reset();
        }
    };

    for (uint32 band = 0; band < bands; ++band) {
        splitter.filterCount[band] = 0;
        if (band == 0) {
            add(0, false, 0, false);
        } else {
            add(band, true, band - 1, false);
            if (band + 1 < bands) {
                add(band, false, band, false);
            }
        }

        if (compensate && band + 1 < bands) {
            for (uint32 crossover = band + 1; crossover + 1 < bands; ++crossover) {
                add(band, false, crossover, true);
            }
        }
    }
}

void ExecuteBandSplitter(void* state, const SoundNodeContext& context) noexcept {
    BandSplitterState& splitter = *static_cast<BandSplitterState*>(state);
    const uint32 bands = SplitterBands(*context.settings);
    const uint32 channels = SplitterChannels(*context.settings);
    const uint32 rate = context.environment->mixRate;
    int32 order = context.IntIn(channels);
    order = order < 0 ? 0
                      : (order > static_cast<int32>(MaxSplitterStages) - 1
                             ? static_cast<int32>(MaxSplitterStages) - 1
                             : order);
    const bool compensate = context.BoolIn(channels + 1);
    // 차수·보정이 바뀌면 처음부터(UE — 상태를 지운다).
    if (order != splitter.order || compensate != splitter.compensate) {
        splitter.order = order;
        splitter.compensate = compensate;
        BuildSplitterFilters(splitter, bands, compensate);
    }

    const uint32 stages = static_cast<uint32>(order) + 1;
    const float maximum = SplitterMaxRateRatio * static_cast<float>(rate);
    const float minimum = SplitterMinCrossover < maximum ? SplitterMinCrossover : maximum;
    audio::BiquadCoefficients low[MaxSplitterBands - 1][MaxSplitterStages];
    audio::BiquadCoefficients high[MaxSplitterBands - 1][MaxSplitterStages];
    for (uint32 crossover = 0; crossover + 1 < bands; ++crossover) {
        const float value = context.FloatIn(channels + 2 + crossover);
        splitter.crossovers[crossover] =
            value < minimum ? minimum : (value > maximum ? maximum : value);
        for (uint32 stage = 0; stage < stages; ++stage) {
            const double q = SplitterStageQ[stages - 1][stage];
            low[crossover][stage] = SplitterStage(false, rate, splitter.crossovers[crossover], q);
            high[crossover][stage] = SplitterStage(true, rate, splitter.crossovers[crossover], q);
        }
    }

    for (uint32 band = 0; band < bands; ++band) {
        for (uint32 index = 0; index < splitter.filterCount[band]; ++index) {
            SplitterFilter& filter = splitter.filters[band][index];
            for (uint32 stage = 0; stage < stages; ++stage) {
                filter.stages[stage].SetCoefficients(filter.high ? high[filter.crossover][stage]
                                                                 : low[filter.crossover][stage]);
                if (filter.compensation) {
                    filter.highStages[stage].SetCoefficients(high[filter.crossover][stage]);
                }
            }
        }
    }

    const usize bytes = static_cast<usize>(context.frames) * sizeof(float);
    audio::PlanarView shared;
    shared.channelCount = channels;
    shared.frameCount = context.frames;
    for (uint32 channel = 0; channel < channels; ++channel) {
        platform::MemoryCopy(splitter.shared[channel], context.AudioIn(channel), bytes);
        shared.channels[channel] = splitter.shared[channel];
    }

    // 단 수가 홀수(Two·Six Pole)면 홀수 띠를 뒤집는다(UE). 보정 필터도 같은 부호로 HP를 더한다.
    const bool invertOdd = stages % 2 == 1;
    const float highSign = invertOdd ? -1.0f : 1.0f;
    const auto apply = [&](SplitterFilter& filter, const audio::PlanarView& view) noexcept {
        if (!filter.compensation) {
            for (uint32 stage = 0; stage < stages; ++stage) {
                filter.stages[stage].Process(view);
            }

            return;
        }

        audio::PlanarView high = view;
        for (uint32 channel = 0; channel < channels; ++channel) {
            platform::MemoryCopy(splitter.scratch[channel], view.channels[channel], bytes);
            high.channels[channel] = splitter.scratch[channel];
        }

        for (uint32 stage = 0; stage < stages; ++stage) {
            filter.stages[stage].Process(view);
            filter.highStages[stage].Process(high);
        }

        for (uint32 channel = 0; channel < channels; ++channel) {
            for (uint32 frame = 0; frame < context.frames; ++frame) {
                view.channels[channel][frame] += highSign * high.channels[channel][frame];
            }
        }
    };

    for (uint32 band = 0; band < bands; ++band) {
        uint32 first = 0;
        if (band > 0) {
            apply(splitter.filters[band][0], shared);
            first = 1;
        }

        audio::PlanarView work;
        work.channelCount = channels;
        work.frameCount = context.frames;
        for (uint32 channel = 0; channel < channels; ++channel) {
            float* target = context.AudioOut(band * channels + channel);
            platform::MemoryCopy(target, splitter.shared[channel], bytes);
            work.channels[channel] = target;
        }

        for (uint32 index = first; index < splitter.filterCount[band]; ++index) {
            apply(splitter.filters[band][index], work);
        }

        if (invertOdd && band % 2 == 1) {
            for (uint32 channel = 0; channel < channels; ++channel) {
                for (uint32 frame = 0; frame < context.frames; ++frame) {
                    work.channels[channel][frame] = -work.channels[channel][frame];
                }
            }
        }
    }
}

} // namespace

const SoundNodeType DynamicFilterNode{"Sound.DynamicFilter",  1,
                                      &DescribeDynamicFilter, &DynamicFilterStateBytes,
                                      &InitDynamicFilter,     &ExecuteDynamicFilter,
                                      &CopySoundNodeState};

const SoundNodeType BandSplitterNode{"Sound.BandSplitter",  1,
                                     &DescribeBandSplitter, &BandSplitterStateBytes,
                                     &InitBandSplitter,     &ExecuteBandSplitter,
                                     &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
