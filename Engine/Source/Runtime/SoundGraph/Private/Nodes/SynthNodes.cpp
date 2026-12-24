#include "OscillatorShapes.h"
#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Audio/Decibels.h>
#include <Audio/DynamicsProcessor.h>
#include <Core/Move.h>

// Super Oscillator·Additive Synth 노드다(Docs/Design/AudioSystem 3.57.38절 — UE 5.8 의미, 결함
// 고침).
namespace rocks::soundgraph::nodes {

namespace {

// --- Super Oscillator ---

constexpr uint32 MaxSuperVoices = 16;
constexpr float DefaultSuperFrequency = 440.0f;
constexpr float DefaultSuperDetune = -0.25f;
constexpr float SuperDetuneLimit = 48.0f;
constexpr float SuperMaxBlendDb = 24.0f;
// Blend 하한(UE MIN_VOLUME_DECIBELS)이다.
constexpr float SuperMinBlendDb = -160.0f;
constexpr float SuperMinPulseWidth = 0.01f;
constexpr float SuperMaxPulseWidth = 0.99f;
constexpr float DefaultSuperWidth = 0.5f;
// voice 이득 앞 고정 이득(UE PreLimiterGain)이다.
constexpr float SuperPreLimiterGain = 0.707f;
constexpr double SuperSemitonesPerOctave = 12.0;
// limiter(UE FDynamicsProcessor 설정)다.
constexpr float SuperLimiterLookaheadMs = 5.0f;
constexpr float SuperLimiterAttackMs = 20.0f;
constexpr float SuperLimiterReleaseMs = 200.0f;
constexpr float SuperLimiterThresholdDb = -6.0f;
constexpr float SuperLimiterRatio = 10.0f;
// 입력 핀이다.
constexpr uint32 SuperEnabledPin = 0;
constexpr uint32 SuperLimitPin = 1;
constexpr uint32 SuperFrequencyPin = 2;
constexpr uint32 SuperModulationPin = 3;
constexpr uint32 SuperDetunePin = 4;
constexpr uint32 SuperEntropyPin = 5;
constexpr uint32 SuperBlendPin = 6;
constexpr uint32 SuperGlidePin = 7;
constexpr uint32 SuperPulseWidthPin = 8;
constexpr uint32 SuperWidthPin = 9;
// UE 모양 순서(Sine·Saw·Triangle·Square) → 오실레이터 모양이다.
constexpr OscShape SuperShapes[] = {OscShape::Sine, OscShape::Saw, OscShape::Triangle,
                                    OscShape::Square};
constexpr int32 LastSuperShape = 3;

struct SuperVoice {
    double phase = 0.0;
    double detuneRatio = 0.0;
    double panRatio = 0.0;
    double entropyTarget = 0.0;
};

struct SuperOscillatorState {
    SuperVoice voices[MaxSuperVoices];
    uint32 count = 0;
    double frequency = 0.0;
    bool started = false;
    audio::DynamicsProcessor* limiter = nullptr;
};

struct SuperOscillatorResource {
    audio::DynamicsProcessor limiter;
};

bool SuperStereo(const SoundNodeSettings& settings) noexcept {
    return settings.ints[2] != 0;
}

Result<void> DescribeSuperOscillator(const SoundNodeSettings& settings,
                                     SoundNodeLayout& layout) noexcept {
    if (settings.ints[0] < 1 || settings.ints[0] > static_cast<int32>(MaxSuperVoices) ||
        settings.ints[1] < 0 || settings.ints[1] > LastSuperShape || settings.ints[2] < 0 ||
        settings.ints[2] > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Enabled", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddInput("Limit Output", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddInput("Frequency", SoundPinType::Float, SoundValue::Float(DefaultSuperFrequency));
    layout.AddInput("Modulation", SoundPinType::Audio);
    layout.AddInput("Detune", SoundPinType::Float, SoundValue::Float(DefaultSuperDetune));
    layout.AddInput("Entropy", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Blend", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Glide", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Pulse Width", SoundPinType::Float, SoundValue::Float(0.5f));
    if (SuperStereo(settings)) {
        layout.AddInput("Width", SoundPinType::Float, SoundValue::Float(DefaultSuperWidth));
        layout.AddOutput("Left", SoundPinType::Audio);
        layout.AddOutput("Right", SoundPinType::Audio);
    } else {
        layout.AddOutput("Audio", SoundPinType::Audio);
    }

    return Result<void>::Success();
}

usize SuperOscillatorStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(SuperOscillatorState);
}

usize SuperOscillatorResourceBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(SuperOscillatorResource);
}

Result<void> CreateSuperOscillatorResource(void* resource, const SoundNodeSettings& settings,
                                           const SoundNodeEnvironment& environment,
                                           Allocator& allocator) noexcept {
    SuperOscillatorResource& created = *ConstructAt<SuperOscillatorResource>(resource);
    audio::DynamicsSettings limiter;
    limiter.mode = audio::DynamicsMode::Compressor;
    limiter.peakMode = audio::EnvelopePeakMode::Peak;
    limiter.lookaheadMs = SuperLimiterLookaheadMs;
    limiter.attackMs = SuperLimiterAttackMs;
    limiter.releaseMs = SuperLimiterReleaseMs;
    limiter.thresholdDb = SuperLimiterThresholdDb;
    limiter.ratio = SuperLimiterRatio;
    limiter.analogMode = true;
    auto made = audio::DynamicsProcessor::TryCreate(
        environment.mixRate, SuperStereo(settings) ? 2u : 1u, limiter, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    created.limiter = Move(made.Value());
    return Result<void>::Success();
}

void DestroySuperOscillatorResource(void* resource) noexcept {
    static_cast<SuperOscillatorResource*>(resource)->~SuperOscillatorResource();
}

// voice 배치(UE FillGeneratorsArray): 가운데, 그다음 양·음 짝(위상·detune·pan 비).
void InitSuperOscillator(void* state, const SoundNodeSettings& settings,
                         const SoundNodeEnvironment& environment) noexcept {
    SuperOscillatorState& super = *ConstructAt<SuperOscillatorState>(state);
    if (environment.resource != nullptr) {
        super.limiter = &static_cast<SuperOscillatorResource*>(environment.resource)->limiter;
        super.limiter->Reset();
    }

    RandomStream random(environment.seed, SoundNodeRandomStream(environment.node));
    const auto count = static_cast<uint32>(settings.ints[0]);
    super.count = 1;
    const uint32 pairs = (count + 1) / 2;
    for (uint32 pair = 0; pair < pairs && super.count < count; ++pair) {
        const double offset = static_cast<double>(pairs - pair) / static_cast<double>(pairs);
        const double sign = pair % 2 == 0 ? 1.0 : -1.0;
        SuperVoice& positive = super.voices[super.count++];
        positive.phase = OscWrap(offset);
        positive.detuneRatio = offset;
        positive.panRatio = offset * sign;
        positive.entropyTarget = static_cast<double>(random.NextFloat01()) * 2.0 - 1.0;
        if (super.count < count) {
            SuperVoice& negative = super.voices[super.count++];
            negative.phase = OscWrap(offset + 0.5);
            negative.detuneRatio = -offset;
            negative.panRatio = -offset * sign;
            negative.entropyTarget = static_cast<double>(random.NextFloat01()) * 2.0 - 1.0;
        }
    }
}

float ClampRange(float value, float low, float high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

void ExecuteSuperOscillator(void* state, const SoundNodeContext& context) noexcept {
    SuperOscillatorState& super = *static_cast<SuperOscillatorState*>(state);
    const bool stereo = SuperStereo(*context.settings);
    const OscShape shape = SuperShapes[context.settings->ints[1]];
    const OscGenerator generator =
        shape == OscShape::Sine ? OscGenerator::Wavetable : OscGenerator::PolySmooth;
    float* left = context.AudioOut(0);
    float* right = stereo ? context.AudioOut(1) : nullptr;
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        left[frame] = 0.0f;
        if (right != nullptr) {
            right[frame] = 0.0f;
        }
    }

    if (!context.BoolIn(SuperEnabledPin)) {
        return;
    }

    const double rate = static_cast<double>(context.environment->mixRate);
    const double nyquist = rate * 0.5;
    const auto clampFrequency = [&](double value) noexcept {
        return value < -nyquist ? -nyquist : (value > nyquist ? nyquist : value);
    };

    const double target = clampFrequency(context.FloatIn(SuperFrequencyPin));
    if (!super.started) {
        super.started = true;
        super.frequency = target;
    }

    const double ease = OscGlideEase(context.FloatIn(SuperGlidePin));
    const double detune =
        ClampRange(context.FloatIn(SuperDetunePin), -SuperDetuneLimit, SuperDetuneLimit);
    const double entropy = ClampRange(context.FloatIn(SuperEntropyPin), 0.0f, 1.0f);
    const float blend = audio::DecibelsToLinear(
        ClampRange(context.FloatIn(SuperBlendPin), SuperMinBlendDb, SuperMaxBlendDb));
    const double width =
        ClampRange(context.FloatIn(SuperPulseWidthPin), SuperMinPulseWidth, SuperMaxPulseWidth);
    const double spread = stereo ? ClampRange(context.FloatIn(SuperWidthPin), 0.0f, 1.0f) : 0.0;
    double multipliers[MaxSuperVoices] = {};
    float leftGains[MaxSuperVoices] = {};
    float rightGains[MaxSuperVoices] = {};
    for (uint32 voice = 0; voice < super.count; ++voice) {
        const SuperVoice& entry = super.voices[voice];
        multipliers[voice] = platform::PlatformMath::Pow(
            2.0, detune / SuperSemitonesPerOctave * (1.0 + entropy * entry.entropyTarget) *
                     entry.detuneRatio);
        const float gain = (voice == 0 ? 1.0f : blend) * SuperPreLimiterGain;
        if (stereo) {
            // 등전력 pan(UE GetStereoPan)이다.
            const double pan = entry.panRatio * spread;
            leftGains[voice] = gain * static_cast<float>(platform::PlatformMath::Sin(
                                          OscPi * 0.5 * (0.5 * (pan + 1.0) + 1.0)));
            rightGains[voice] =
                gain * static_cast<float>(platform::PlatformMath::Sin(OscPi * 0.25 * (pan + 1.0)));
        } else {
            leftGains[voice] = gain;
        }
    }

    const float* modulation = context.AudioIn(SuperModulationPin);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        super.frequency =
            ease >= 1.0 ? target : super.frequency + ease * (target - super.frequency);
        for (uint32 voice = 0; voice < super.count; ++voice) {
            SuperVoice& entry = super.voices[voice];
            const double delta =
                clampFrequency(super.frequency * multipliers[voice] + modulation[frame]) / rate;
            const auto value =
                static_cast<float>(OscValue(shape, generator, entry.phase, delta, width));
            left[frame] += value * leftGains[voice];
            if (right != nullptr) {
                right[frame] += value * rightGains[voice];
            }

            entry.phase = OscWrap(entry.phase + delta);
        }
    }

    if (context.BoolIn(SuperLimitPin) && super.limiter != nullptr) {
        audio::PlanarView view;
        view.channelCount = stereo ? 2u : 1u;
        view.frameCount = context.frames;
        view.channels[0] = left;
        if (right != nullptr) {
            view.channels[1] = right;
        }

        super.limiter->Process(view);
    }
}

// --- Additive Synth ---

constexpr float DefaultAdditiveFrequency = 440.0f;

struct AdditiveState {
    double phases[MaxSoundGraphArray] = {};
    float phaseDegrees[MaxSoundGraphArray] = {};
    uint32 count = 0;
    bool started = false;
};

Result<void> DescribeAdditiveSynth(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Base Frequency", SoundPinType::Float,
                    SoundValue::Float(DefaultAdditiveFrequency));
    layout.AddInput("Harmonic Multipliers", SoundPinType::FloatArray);
    layout.AddInput("Amplitudes", SoundPinType::FloatArray);
    layout.AddInput("Phases", SoundPinType::FloatArray);
    layout.AddInput("Pan Amounts", SoundPinType::FloatArray);
    layout.AddOutput("Out Left Audio", SoundPinType::Audio);
    layout.AddOutput("Out Right Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

usize AdditiveStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(AdditiveState);
}

void InitAdditive(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<AdditiveState>(state);
    (void)OscSineTable();
}

// i번째 값(빈 배열은 fallback, 아니면 i mod 길이 — UE)이다.
float WrappedArrayValue(const SoundArrayView& view, uint32 index, float fallback) noexcept {
    return view.count == 0 ? fallback : view.Elements<float>()[index % view.count];
}

void ExecuteAdditiveSynth(void* state, const SoundNodeContext& context) noexcept {
    AdditiveState& additive = *static_cast<AdditiveState*>(state);
    const double rate = static_cast<double>(context.environment->mixRate);
    const double nyquist = rate * 0.5;
    double base = context.FloatIn(0);
    base = base < 0.0 ? 0.0 : (base > nyquist ? nyquist : base);
    const SoundArrayView& harmonics = context.ArrayIn(1);
    const SoundArrayView& amplitudes = context.ArrayIn(2);
    const SoundArrayView& phases = context.ArrayIn(3);
    const SoundArrayView& pans = context.ArrayIn(4);
    const uint32 count =
        harmonics.count < MaxSoundGraphArray ? harmonics.count : MaxSoundGraphArray;
    // 부분음 수가 바뀌면 위상을 처음부터(UE), 아니면 부분음마다 바뀐 위상만 옮긴다(UE는 칸 공유 —
    // 고침).
    const bool rebuild = !additive.started || count != additive.count;
    additive.started = true;
    additive.count = count;
    for (uint32 index = 0; index < count; ++index) {
        const float degrees = ClampRange(WrappedArrayValue(phases, index, 0.0f), 0.0f, 360.0f);
        if (rebuild || degrees != additive.phaseDegrees[index]) {
            additive.phaseDegrees[index] = degrees;
            additive.phases[index] = OscPhaseFromDegrees(degrees);
        }
    }

    float* left = context.AudioOut(0);
    float* right = context.AudioOut(1);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        left[frame] = 0.0f;
        right[frame] = 0.0f;
    }

    for (uint32 index = 0; index < count; ++index) {
        const double limit = base > 0.0 ? nyquist / base : 0.0;
        double multiplier = harmonics.Elements<float>()[index];
        multiplier = multiplier < 0.0 ? 0.0 : (multiplier > limit ? limit : multiplier);
        const double delta = base * multiplier / rate;
        const float amplitude = ClampRange(WrappedArrayValue(amplitudes, index, 1.0f), 0.0f, 1.0f);
        // 등전력 pan — 빈 배열은 pan 0(UE는 1.0·1.0 — 고침).
        const double pan = ClampRange(WrappedArrayValue(pans, index, 0.0f), -1.0f, 1.0f);
        const double fraction = 0.5 * (pan + 1.0);
        const auto leftGain =
            static_cast<float>(platform::PlatformMath::Cos(OscPi * 0.5 * fraction)) * amplitude;
        const auto rightGain =
            static_cast<float>(platform::PlatformMath::Sin(OscPi * 0.5 * fraction)) * amplitude;
        double phase = additive.phases[index];
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            const auto value = static_cast<float>(OscSine(OscGenerator::Wavetable, phase));
            left[frame] += value * leftGain;
            right[frame] += value * rightGain;
            phase = OscWrap(phase + delta);
        }

        additive.phases[index] = phase;
    }
}

void CarrySuperOscillator(SoundNodeCarry& carry) noexcept {
    audio::DynamicsProcessor* limiter = carry.To<SuperOscillatorState>().limiter;
    carry.CopyState();
    carry.To<SuperOscillatorState>().limiter = limiter;
    if (limiter != nullptr && carry.From<SuperOscillatorState>().limiter != nullptr) {
        limiter->CopyStateFrom(*carry.From<SuperOscillatorState>().limiter);
    }
}

} // namespace

const SoundNodeType SuperOscillatorNode{"Sound.SuperOscillator",
                                        1,
                                        &DescribeSuperOscillator,
                                        &SuperOscillatorStateBytes,
                                        &InitSuperOscillator,
                                        &ExecuteSuperOscillator,
                                        &CarrySuperOscillator,
                                        nullptr,
                                        nullptr,
                                        &SuperOscillatorResourceBytes,
                                        &CreateSuperOscillatorResource,
                                        &DestroySuperOscillatorResource};

const SoundNodeType AdditiveSynthNode{"Sound.AdditiveSynth",  1,
                                      &DescribeAdditiveSynth, &AdditiveStateBytes,
                                      &InitAdditive,          &ExecuteAdditiveSynth,
                                      &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
