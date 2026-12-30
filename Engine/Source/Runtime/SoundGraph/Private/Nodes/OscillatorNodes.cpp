#include "OscillatorShapes.h"
#include "SoundNodeList.h"

#include <Core/Move.h>

// 오실레이터·LFO 노드다(Docs/Design/AudioSystem 3.57.36절 — UE Sine·Saw·Square·Triangle·LFO).
namespace rocks::soundgraph::nodes {

const float* OscSineTable() noexcept {
    struct Table {
        float values[OscSineTableSize] = {};

        Table() noexcept {
            for (uint32 index = 0; index < OscSineTableSize; ++index) {
                values[index] = static_cast<float>(platform::PlatformMath::Sin(
                    OscTwoPi * static_cast<double>(index) / OscSineTableSize));
            }
        }
    };

    static const Table table;
    return table.values;
}

namespace {

// 오실레이터 입력 핀이다.
constexpr uint32 OscEnabledPin = 0;
constexpr uint32 OscBipolarPin = 1;
constexpr uint32 OscFrequencyPin = 2;
constexpr uint32 OscModulationPin = 3;
constexpr uint32 OscSyncPin = 4;
constexpr uint32 OscPhaseOffsetPin = 5;
constexpr uint32 OscGlidePin = 6;
constexpr uint32 OscPulseWidthPin = 7;
constexpr float DefaultOscFrequency = 440.0f;
constexpr float DefaultPulseWidth = 0.5f;
// LFO 입력 핀·기본값이다.
constexpr uint32 LfoFrequencyPin = 0;
constexpr uint32 LfoShapePin = 1;
constexpr uint32 LfoMinPin = 2;
constexpr uint32 LfoMaxPin = 3;
constexpr uint32 LfoSyncPin = 4;
constexpr uint32 LfoPhaseOffsetPin = 5;
constexpr uint32 LfoPulseWidthPin = 6;
constexpr float DefaultLfoFrequency = 5.0f;
constexpr int32 LastOscShape = static_cast<int32>(OscShape::Triangle);

OscShape OscShapeSetting(const SoundNodeSettings& settings) noexcept {
    return static_cast<OscShape>(settings.ints[0]);
}

OscGenerator OscGeneratorSetting(const SoundNodeSettings& settings) noexcept {
    return static_cast<OscGenerator>(settings.ints[1]);
}

// 모양별 생성기 범위다(Sine 4, Saw·Square 2, Triangle 1).
bool ValidOscillator(const SoundNodeSettings& settings) noexcept {
    switch (OscShapeSetting(settings)) {
    case OscShape::Sine:
        return settings.ints[1] >= 0 &&
               settings.ints[1] <= static_cast<int32>(OscGenerator::Rotation);
    case OscShape::Saw:
    case OscShape::Square:
        return settings.ints[1] >= 0 &&
               settings.ints[1] <= static_cast<int32>(OscGenerator::Trivial);
    case OscShape::Triangle:
        return settings.ints[1] == 0;
    default:
        return false;
    }
}

float ClampUnit(float value) noexcept {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

// --- 오실레이터 ---

struct OscillatorState {
    double phase = 0.0;
    double frequency = 0.0;
    bool started = false;
};

Result<void> DescribeOscillator(const SoundNodeSettings& settings,
                                SoundNodeLayout& layout) noexcept {
    if (!ValidOscillator(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Enabled", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddInput("Bi Polar", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddInput("Frequency", SoundPinType::Float, SoundValue::Float(DefaultOscFrequency));
    layout.AddInput("Modulation", SoundPinType::Audio);
    layout.AddInput("Sync", SoundPinType::Trigger);
    layout.AddInput("Phase Offset", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Glide", SoundPinType::Float, SoundValue::Float(0.0f));
    if (OscShapeSetting(settings) == OscShape::Square) {
        layout.AddInput("Pulse Width", SoundPinType::Float, SoundValue::Float(DefaultPulseWidth));
    }

    layout.AddOutput("Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

usize OscillatorStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(OscillatorState);
}

void InitOscillator(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<OscillatorState>(state);
    (void)OscSineTable();
}

void ExecuteOscillator(void* state, const SoundNodeContext& context) noexcept {
    OscillatorState& osc = *static_cast<OscillatorState*>(state);
    const OscShape shape = OscShapeSetting(*context.settings);
    const OscGenerator generator = OscGeneratorSetting(*context.settings);
    const double rate = static_cast<double>(context.environment->mixRate);
    const double nyquist = rate * 0.5;
    const auto clampFrequency = [&](double value) noexcept {
        return value < -nyquist ? -nyquist : (value > nyquist ? nyquist : value);
    };

    const bool enabled = context.BoolIn(OscEnabledPin);
    const bool bipolar = context.BoolIn(OscBipolarPin);
    const double target = clampFrequency(static_cast<double>(context.FloatIn(OscFrequencyPin)));
    const double ease = OscGlideEase(context.FloatIn(OscGlidePin));
    const double width = shape == OscShape::Square ? ClampUnit(context.FloatIn(OscPulseWidthPin))
                                                   : DefaultPulseWidth;
    const double offset = OscPhaseFromDegrees(context.FloatIn(OscPhaseOffsetPin));
    if (!osc.started) {
        osc.started = true;
        osc.phase = offset;
        osc.frequency = target;
    }

    const float* modulation = context.AudioIn(OscModulationPin);
    float* out = context.AudioOut(0);
    const auto render = [&](uint32 from, uint32 to) noexcept {
        for (uint32 frame = from; frame < to; ++frame) {
            if (!enabled) {
                out[frame] = 0.0f;
                continue;
            }

            osc.frequency = ease >= 1.0 ? target : osc.frequency + ease * (target - osc.frequency);
            const double delta =
                clampFrequency(osc.frequency + static_cast<double>(modulation[frame])) / rate;
            double value = OscValue(shape, generator, osc.phase, delta, width);
            value = bipolar ? value : 0.5 * value + 0.5;
            out[frame] = static_cast<float>(value);
            osc.phase = OscWrap(osc.phase + delta);
        }
    };

    // Sync는 frame 정확히 위상만 되돌린다(glide는 그대로 — UE는 지운다).
    context.TriggerIn(OscSyncPin)
        .ExecuteBlock(context.frames, render, [&](uint32 from, uint32 to) noexcept {
            osc.phase = offset;
            render(from, to);
        });
}

// --- LFO(블록 값) ---

struct LfoState {
    double phase = 0.0;
    bool started = false;
};

Result<void> DescribeLfo(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Frequency", SoundPinType::Float, SoundValue::Float(DefaultLfoFrequency));
    layout.AddInput("Shape", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(OscShape::Sine)));
    layout.AddInput("Min Value", SoundPinType::Float, SoundValue::Float(-1.0f));
    layout.AddInput("Max Value", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Sync", SoundPinType::Trigger);
    layout.AddInput("Phase Offset", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Pulse Width", SoundPinType::Float, SoundValue::Float(DefaultPulseWidth));
    layout.AddOutput("Out", SoundPinType::Float);
    return Result<void>::Success();
}

usize LfoStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(LfoState);
}

void InitLfo(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<LfoState>(state);
    (void)OscSineTable();
}

void ExecuteLfo(void* state, const SoundNodeContext& context) noexcept {
    LfoState& lfo = *static_cast<LfoState*>(state);
    const double blockRate =
        static_cast<double>(context.environment->mixRate) / static_cast<double>(context.frames);
    double frequency = static_cast<double>(context.FloatIn(LfoFrequencyPin));
    frequency = frequency < 0.0 ? 0.0 : (frequency > blockRate * 0.5 ? blockRate * 0.5 : frequency);
    const double delta = frequency / blockRate;
    if (!lfo.started || context.TriggerIn(LfoSyncPin).IsTriggered()) {
        lfo.started = true;
        lfo.phase = OscPhaseFromDegrees(context.FloatIn(LfoPhaseOffsetPin));
    }

    int32 shape = context.IntIn(LfoShapePin);
    shape = shape < 0 ? 0 : (shape > LastOscShape ? LastOscShape : shape);
    // LFO 모양 번호는 UE 순서(Sine·Saw·Triangle·Square)다.
    constexpr OscShape LfoShapes[] = {OscShape::Sine, OscShape::Saw, OscShape::Triangle,
                                      OscShape::Square};
    const OscShape lfoShape = LfoShapes[shape];
    const OscGenerator generator =
        lfoShape == OscShape::Sine ? OscGenerator::Wavetable : OscGenerator::PolySmooth;
    const double value = OscValue(lfoShape, generator, lfo.phase, delta,
                                  ClampUnit(context.FloatIn(LfoPulseWidthPin)));
    const double minimum = static_cast<double>(context.FloatIn(LfoMinPin));
    const double maximum = static_cast<double>(context.FloatIn(LfoMaxPin));
    double unit = (value + 1.0) * 0.5;
    unit = unit < 0.0 ? 0.0 : (unit > 1.0 ? 1.0 : unit);
    context.FloatOut(0) = static_cast<float>(minimum + (maximum - minimum) * unit);
    lfo.phase = OscWrap(lfo.phase + delta);
}

} // namespace

const SoundNodeType OscillatorNode{"Sound.Oscillator",  1,
                                   &DescribeOscillator, &OscillatorStateBytes,
                                   &InitOscillator,     &ExecuteOscillator,
                                   &CopySoundNodeState};

const SoundNodeType LfoNode{"Sound.Lfo", 1,           &DescribeLfo,       &LfoStateBytes,
                            &InitLfo,    &ExecuteLfo, &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
