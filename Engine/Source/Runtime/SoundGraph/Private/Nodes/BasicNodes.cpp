#include "SoundNodeList.h"

#include <Audio/Decibels.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 기본 노드 묶음이다(Docs/Design/AudioSystem 3.57.A — f2): 상수, Audio·Float 더하기·곱하기, Gain,
// Mixer, 변환(dB·semitone·MIDI·BPM). UE 대응: Literal·Value, MetasoundMathNodes,
// MetasoundMixerNode,
// MetasoundDecibelsToLinearGain·LinearGainToDecibels·SemitoneToFreqMultiplier·FreqMultiplierToSemitone·
// MIDIToFreq·FreqToMIDI·BPMToSeconds.
namespace rocks::soundgraph::nodes {

namespace {

// Mixer 입력 수·채널 수 상한이다(UE Mono·Stereo Mixer 2–8).
constexpr int32 MaxMixerInputs = 8;
constexpr int32 MixerStereoChannels = 2;
// 반음 하나·옥타브의 반음 수와 MIDI A4(69 = 440 Hz)다(UE MIDI·semitone 변환식).
constexpr float SemitonesPerOctave = 12.0f;
constexpr float MidiA4Note = 69.0f;
constexpr float MidiA4Frequency = 440.0f;
// MIDI 노트 범위 끝과 기본 노트(UE MIDI To Frequency)다.
constexpr float MaxMidiNote = 127.0f;
constexpr float DefaultMidiNote = 60.0f;
// 분당 초·온음표의 4분음표 수다(UE BPM To Seconds — 60 / BPM × 4 / Divisions × Multiplier).
constexpr double SecondsPerMinute = 60.0;
constexpr double QuartersPerWhole = 4.0;
constexpr float DefaultWholeDivisions = 4.0f;
// 선형 → dB 하한(UE SMALL_NUMBER)이다.
constexpr float DecibelFloorLinear = 1.0e-8f;

constexpr StringView MixerMonoInputNames[MaxMixerInputs] = {"In 0", "In 1", "In 2", "In 3",
                                                            "In 4", "In 5", "In 6", "In 7"};
constexpr StringView MixerLeftInputNames[MaxMixerInputs] = {"In 0 L", "In 1 L", "In 2 L", "In 3 L",
                                                            "In 4 L", "In 5 L", "In 6 L", "In 7 L"};
constexpr StringView MixerRightInputNames[MaxMixerInputs] = {
    "In 0 R", "In 1 R", "In 2 R", "In 3 R", "In 4 R", "In 5 R", "In 6 R", "In 7 R"};
constexpr StringView MixerGainNames[MaxMixerInputs] = {"Gain 0", "Gain 1", "Gain 2", "Gain 3",
                                                       "Gain 4", "Gain 5", "Gain 6", "Gain 7"};

usize NoState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void NoInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

// --- 상수 ---

// --- Audio 산술 ---

Result<void> DescribeAudioBinary(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("A", SoundPinType::Audio);
    layout.AddInput("B", SoundPinType::Audio);
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

void ExecuteAddAudio(void*, const SoundNodeContext& context) noexcept {
    const float* a = context.AudioIn(0);
    const float* b = context.AudioIn(1);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = a[frame] + b[frame];
    }
}

void ExecuteMultiplyAudio(void*, const SoundNodeContext& context) noexcept {
    const float* a = context.AudioIn(0);
    const float* b = context.AudioIn(1);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = a[frame] * b[frame];
    }
}

// Gain: 블록마다 지난 이득에서 지금 이득으로 선형 ramp한다(첫 블록은 지금 값 — 계단 소리 없음).
struct GainState {
    float last = 0.0f;
    bool started = false;
};

Result<void> DescribeGain(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Gain", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize GainStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(GainState);
}

void InitGain(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<GainState>(state);
}

void RampInto(float* out, const float* in, float start, float end, uint32 frames) noexcept {
    const float step = (end - start) / static_cast<float>(frames);
    for (uint32 frame = 0; frame < frames; ++frame) {
        out[frame] = in[frame] * (start + step * static_cast<float>(frame));
    }
}

void ExecuteGain(void* state, const SoundNodeContext& context) noexcept {
    GainState& gain = *static_cast<GainState*>(state);
    const float target = context.FloatIn(1);
    const float start = gain.started ? gain.last : target;
    RampInto(context.AudioOut(0), context.AudioIn(0), start, target, context.frames);
    gain.last = target;
    gain.started = true;
}

// --- Float 산술 ---

Result<void> DescribeFloatBinary(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("A", SoundPinType::Float);
    layout.AddInput("B", SoundPinType::Float);
    layout.AddOutput("Out", SoundPinType::Float);
    return Result<void>::Success();
}

void ExecuteAddFloat(void*, const SoundNodeContext& context) noexcept {
    context.FloatOut(0) = context.FloatIn(0) + context.FloatIn(1);
}

void ExecuteMultiplyFloat(void*, const SoundNodeContext& context) noexcept {
    context.FloatOut(0) = context.FloatIn(0) * context.FloatIn(1);
}

// --- Mixer(UE Mono·Stereo Mixer N: 입력마다 이득을 곱해 더한다, 이득은 블록 ramp) ---

struct MixerState {
    float last[MaxMixerInputs] = {};
    bool started = false;
};

bool IsMixerSettings(const SoundNodeSettings& settings) noexcept {
    return settings.ints[0] >= 1 && settings.ints[0] <= MaxMixerInputs &&
           (settings.ints[1] == 1 || settings.ints[1] == MixerStereoChannels);
}

Result<void> DescribeMixer(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (!IsMixerSettings(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool stereo = settings.ints[1] == MixerStereoChannels;
    for (int32 input = 0; input < settings.ints[0]; ++input) {
        if (stereo) {
            layout.AddInput(MixerLeftInputNames[input], SoundPinType::Audio);
            layout.AddInput(MixerRightInputNames[input], SoundPinType::Audio);
        } else {
            layout.AddInput(MixerMonoInputNames[input], SoundPinType::Audio);
        }

        layout.AddInput(MixerGainNames[input], SoundPinType::Float, SoundValue::Float(1.0f));
    }

    if (stereo) {
        layout.AddOutput("Out L", SoundPinType::Audio);
        layout.AddOutput("Out R", SoundPinType::Audio);
    } else {
        layout.AddOutput("Out", SoundPinType::Audio);
    }

    return Result<void>::Success();
}

usize MixerStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(MixerState);
}

void InitMixer(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<MixerState>(state);
}

void ExecuteMixer(void* state, const SoundNodeContext& context) noexcept {
    MixerState& mixer = *static_cast<MixerState*>(state);
    const int32 inputs = context.settings->ints[0];
    const uint32 channels = static_cast<uint32>(context.settings->ints[1]);
    const uint32 stride = channels + 1;
    const float step = 1.0f / static_cast<float>(context.frames);
    for (uint32 channel = 0; channel < channels; ++channel) {
        float* out = context.AudioOut(channel);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] = 0.0f;
        }
    }

    for (int32 input = 0; input < inputs; ++input) {
        const uint32 base = static_cast<uint32>(input) * stride;
        const float target = context.FloatIn(base + channels);
        const float start = mixer.started ? mixer.last[input] : target;
        const float delta = target - start;
        for (uint32 channel = 0; channel < channels; ++channel) {
            const float* in = context.AudioIn(base + channel);
            float* out = context.AudioOut(channel);
            for (uint32 frame = 0; frame < context.frames; ++frame) {
                out[frame] += in[frame] * (start + delta * step * static_cast<float>(frame));
            }
        }

        mixer.last[input] = target;
    }

    mixer.started = true;
}

// --- 변환 ---

Result<void> DescribeFloatUnary(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Float);
    layout.AddOutput("Out", SoundPinType::Float);
    return Result<void>::Success();
}

void ExecuteDecibelsToLinear(void*, const SoundNodeContext& context) noexcept {
    context.FloatOut(0) = audio::DecibelsToLinear(context.FloatIn(0));
}

void ExecuteLinearToDecibels(void*, const SoundNodeContext& context) noexcept {
    context.FloatOut(0) = audio::LinearToDecibels(context.FloatIn(0), DecibelFloorLinear);
}

void ExecuteSemitoneToRatio(void*, const SoundNodeContext& context) noexcept {
    context.FloatOut(0) = static_cast<float>(platform::PlatformMath::Pow(
        2.0, static_cast<double>(context.FloatIn(0) / SemitonesPerOctave)));
}

void ExecuteRatioToSemitone(void*, const SoundNodeContext& context) noexcept {
    const float ratio = context.FloatIn(0);
    context.FloatOut(0) =
        ratio > 0.0f ? static_cast<float>(SemitonesPerOctave *
                                          platform::PlatformMath::Log2(static_cast<double>(ratio)))
                     : 0.0f;
}

// MIDI To Frequency(3.57.43절 f6f — 설정 ints[0] 0 Float·1 Int 입력, 기본 60, [0, 127]로 자른다 —
// UE. Int도 float 결과다 — UE Int 변형은 Hz 아래를 버린다: 고침).
Result<void> DescribeMidiToFrequency(const SoundNodeSettings& settings,
                                     SoundNodeLayout& layout) noexcept {
    if (settings.ints[0] < 0 || settings.ints[0] > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (settings.ints[0] == 0) {
        layout.AddInput("In", SoundPinType::Float, SoundValue::Float(DefaultMidiNote));
    } else {
        layout.AddInput("In", SoundPinType::Int,
                        SoundValue::Int(static_cast<int32>(DefaultMidiNote)));
    }

    layout.AddOutput("Out", SoundPinType::Float);
    return Result<void>::Success();
}

void ExecuteMidiToFrequency(void*, const SoundNodeContext& context) noexcept {
    float note =
        context.settings->ints[0] == 0 ? context.FloatIn(0) : static_cast<float>(context.IntIn(0));
    note = note < 0.0f ? 0.0f : (note > MaxMidiNote ? MaxMidiNote : note);
    context.FloatOut(0) =
        MidiA4Frequency * static_cast<float>(platform::PlatformMath::Pow(
                              2.0, static_cast<double>((note - MidiA4Note) / SemitonesPerOctave)));
}

void ExecuteFrequencyToMidi(void*, const SoundNodeContext& context) noexcept {
    const float frequency = context.FloatIn(0);
    context.FloatOut(0) =
        frequency > 0.0f
            ? MidiA4Note + static_cast<float>(SemitonesPerOctave *
                                              platform::PlatformMath::Log2(
                                                  static_cast<double>(frequency / MidiA4Frequency)))
            : 0.0f;
}

Result<void> DescribeBpmToSeconds(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("BPM", SoundPinType::Float, SoundValue::Float(90.0f));
    layout.AddInput("Beat Multiplier", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Divisions Of Whole Note", SoundPinType::Float,
                    SoundValue::Float(DefaultWholeDivisions));
    layout.AddOutput("Seconds", SoundPinType::Time);
    return Result<void>::Success();
}

void ExecuteBpmToSeconds(void*, const SoundNodeContext& context) noexcept {
    const double bpm = static_cast<double>(context.FloatIn(0));
    const double multiplier = static_cast<double>(context.FloatIn(1));
    const double divisions = static_cast<double>(context.FloatIn(2));
    context.TimeOut(0) = bpm > 0.0 && divisions > 0.0
                             ? SecondsPerMinute / bpm * (QuartersPerWhole / divisions) * multiplier
                             : 0.0;
}

// --- 자동 변환(Sound.Convert — 3.57.17절, UE TAutoConverterNode) ---

// 설정 ints[0] = 원래 타입, ints[1] = 바꿀 타입(SoundPinType 값 — Float·Int·Bool·Time 사이, 다름).
bool IsConvertScalar(int32 type) noexcept {
    return type == static_cast<int32>(SoundPinType::Float) ||
           type == static_cast<int32>(SoundPinType::Int) ||
           type == static_cast<int32>(SoundPinType::Bool) ||
           type == static_cast<int32>(SoundPinType::Time);
}

// Float ↔ Audio 변환이다(UE ConversionFloatToAudio·AudioToFloat — Int·Bool·Time ↔ Audio는 없다).
bool IsAudioConvert(int32 from, int32 to) noexcept {
    const auto audio = static_cast<int32>(SoundPinType::Audio);
    const auto real = static_cast<int32>(SoundPinType::Float);
    return (from == real && to == audio) || (from == audio && to == real);
}

Result<void> DescribeConvert(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const bool scalar = IsConvertScalar(settings.ints[0]) && IsConvertScalar(settings.ints[1]);
    if ((!scalar && !IsAudioConvert(settings.ints[0], settings.ints[1])) ||
        settings.ints[0] == settings.ints[1]) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("In", static_cast<SoundPinType>(settings.ints[0]));
    layout.AddOutput("Out", static_cast<SoundPinType>(settings.ints[1]));
    return Result<void>::Success();
}

// 입력 값을 double로 읽는다(Bool은 1·0).
double ConvertInputValue(const SoundNodeContext& context, SoundPinType from) noexcept {
    switch (from) {
    case SoundPinType::Int:
        return static_cast<double>(context.IntIn(0));
    case SoundPinType::Bool:
        return context.BoolIn(0) ? 1.0 : 0.0;
    case SoundPinType::Time:
        return context.TimeIn(0);
    default:
        return static_cast<double>(context.FloatIn(0));
    }
}

// 0 쪽으로 버리고 int32 범위로 자른다(NaN은 0 — UE static_cast의 미정의 범위를 정한다).
int32 ConvertToInt(double value) noexcept {
    if (!(value == value)) {
        return 0;
    }

    if (value >= static_cast<double>(NumericLimits<int32>::Max())) {
        return NumericLimits<int32>::Max();
    }

    if (value <= static_cast<double>(NumericLimits<int32>::Min())) {
        return NumericLimits<int32>::Min();
    }

    return static_cast<int32>(value);
}

void ExecuteConvert(void*, const SoundNodeContext& context) noexcept {
    const auto from = static_cast<SoundPinType>(context.settings->ints[0]);
    const auto to = static_cast<SoundPinType>(context.settings->ints[1]);
    // Float → Audio는 모든 표본을 그 값으로(블록 상수), Audio → Float는 블록 평균이다(UE).
    if (to == SoundPinType::Audio) {
        const float value = context.FloatIn(0);
        float* out = context.AudioOut(0);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] = value;
        }

        return;
    }

    if (from == SoundPinType::Audio) {
        const float* in = context.AudioIn(0);
        double sum = 0.0;
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            sum += static_cast<double>(in[frame]);
        }

        context.FloatOut(0) = static_cast<float>(sum / static_cast<double>(context.frames));
        return;
    }

    const double value =
        ConvertInputValue(context, static_cast<SoundPinType>(context.settings->ints[0]));
    switch (static_cast<SoundPinType>(context.settings->ints[1])) {
    case SoundPinType::Int:
        context.IntOut(0) = ConvertToInt(value);
        break;
    case SoundPinType::Bool:
        context.BoolOut(0) = value != 0.0;
        break;
    case SoundPinType::Time:
        context.TimeOut(0) = value;
        break;
    default:
        context.FloatOut(0) = static_cast<float>(value);
        break;
    }
}

} // namespace

const SoundNodeType AddAudioNode{"Sound.Add.Audio",  1,       &DescribeAudioBinary,
                                 &NoState,           &NoInit, &ExecuteAddAudio,
                                 &CopySoundNodeState};
const SoundNodeType MultiplyAudioNode{
    "Sound.Multiply.Audio", 1, &DescribeAudioBinary, &NoState, &NoInit, &ExecuteMultiplyAudio,
    &CopySoundNodeState};
const SoundNodeType GainNode{
    "Sound.Gain", 1, &DescribeGain, &GainStateBytes, &InitGain, &ExecuteGain, &CopySoundNodeState};
const SoundNodeType AddFloatNode{"Sound.Add.Float",  1,       &DescribeFloatBinary,
                                 &NoState,           &NoInit, &ExecuteAddFloat,
                                 &CopySoundNodeState};
const SoundNodeType MultiplyFloatNode{
    "Sound.Multiply.Float", 1, &DescribeFloatBinary, &NoState, &NoInit, &ExecuteMultiplyFloat,
    &CopySoundNodeState};
const SoundNodeType MixerNode{"Sound.Mixer",      1,          &DescribeMixer,
                              &MixerStateBytes,   &InitMixer, &ExecuteMixer,
                              &CopySoundNodeState};
const SoundNodeType DecibelsToLinearNode{
    "Sound.DecibelsToLinear", 1, &DescribeFloatUnary, &NoState, &NoInit, &ExecuteDecibelsToLinear,
    &CopySoundNodeState};
const SoundNodeType LinearToDecibelsNode{
    "Sound.LinearToDecibels", 1, &DescribeFloatUnary, &NoState, &NoInit, &ExecuteLinearToDecibels,
    &CopySoundNodeState};
const SoundNodeType SemitoneToRatioNode{
    "Sound.SemitoneToRatio", 1, &DescribeFloatUnary, &NoState, &NoInit, &ExecuteSemitoneToRatio,
    &CopySoundNodeState};
const SoundNodeType RatioToSemitoneNode{
    "Sound.RatioToSemitone", 1, &DescribeFloatUnary, &NoState, &NoInit, &ExecuteRatioToSemitone,
    &CopySoundNodeState};
const SoundNodeType MidiToFrequencyNode{"Sound.MidiToFrequency",
                                        1,
                                        &DescribeMidiToFrequency,
                                        &NoState,
                                        &NoInit,
                                        &ExecuteMidiToFrequency,
                                        &CopySoundNodeState};
const SoundNodeType FrequencyToMidiNode{
    "Sound.FrequencyToMidi", 1, &DescribeFloatUnary, &NoState, &NoInit, &ExecuteFrequencyToMidi,
    &CopySoundNodeState};
const SoundNodeType BpmToSecondsNode{
    "Sound.BpmToSeconds", 1, &DescribeBpmToSeconds, &NoState, &NoInit, &ExecuteBpmToSeconds,
    &CopySoundNodeState};
const SoundNodeType ConvertNode{
    "Sound.Convert", 1, &DescribeConvert, &NoState, &NoInit, &ExecuteConvert, &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
