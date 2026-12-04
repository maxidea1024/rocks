#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// Delay 노드다(Docs/Design/AudioSystem 3.57.24절 f5c, UE MetasoundDelayNode·Audio::FDelay). 원형
// 지연선에 먼저 쓰고 읽는다(지연 0은 지금 입력), 읽기는 lerp(buf[r], buf[r − 1], 소수부). 설정
// floats[0] = 최대 지연(초 — 문서 노드 속성, 생성 때만 — UE Max Delay Time 생성자 값). Delay Time은
// Time(블록마다) 또는 Audio(표본마다) 변형이다.
namespace rocks::soundgraph::nodes {

namespace {

constexpr float MinMaxDelaySeconds = 0.001f;
constexpr float MaxMaxDelaySeconds = 1000.0f;
constexpr float DefaultMaxDelaySeconds = 5.0f;
constexpr double DefaultDelayLineSeconds = 1.0;
// UE au.DSP.DelayResetFadeLengthSamples 기본값이다.
constexpr int32 DelayResetFadeFrames = 64;
// UE SMALL_NUMBER(feedback 상한 1 − ε)다.
constexpr float DelaySmallNumber = 1.0e-8f;

struct DelayLineState {
    uint32 capacity = 0;
    uint32 write = 0;
    double delay = 0.0;
    float feedback = 0.0f;
    // 입력 fade-in(Reset 뒤 — UE InputAttenuation: −1 − 1/N에서 frame마다 +1/N, 이득 max(값, 0)).
    float inputAttenuation = 1.0f;
    float inputStep = 0.0f;
    // 지연선 표본이 뒤따른다.
};

float MaxDelaySeconds(const SoundNodeSettings& settings) noexcept {
    const float requested = settings.floats[0] > 0.0f ? settings.floats[0] : DefaultMaxDelaySeconds;
    return requested < MinMaxDelaySeconds
               ? MinMaxDelaySeconds
               : (requested > MaxMaxDelaySeconds ? MaxMaxDelaySeconds : requested);
}

// 지연선 칸 수다(UE int(최대 s × fs) + 1).
uint32 DelayCapacity(const SoundNodeSettings& settings, uint32 rate) noexcept {
    return static_cast<uint32>(static_cast<double>(MaxDelaySeconds(settings)) *
                               static_cast<double>(rate)) +
           1u;
}

float* DelayBuffer(DelayLineState& line) noexcept {
    return reinterpret_cast<float*>(&line + 1);
}

Result<void> DescribeDelayNode(const SoundNodeSettings& settings,
                               SoundNodeLayout& layout) noexcept {
    const auto timeType = static_cast<SoundPinType>(settings.ints[0]);
    if (timeType != SoundPinType::Time && timeType != SoundPinType::Audio) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("In", SoundPinType::Audio);
    if (timeType == SoundPinType::Time) {
        layout.AddInput("Delay Time", SoundPinType::Time,
                        SoundValue::Time(DefaultDelayLineSeconds));
    } else {
        layout.AddInput("Delay Time", SoundPinType::Audio);
    }

    layout.AddInput("Dry Level", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Wet Level", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Feedback", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize DelayNodeStateBytes(const SoundNodeSettings& settings,
                          const SoundNodeEnvironment& environment) noexcept {
    return sizeof(DelayLineState) +
           static_cast<usize>(DelayCapacity(settings, environment.mixRate)) * sizeof(float);
}

void InitDelayNode(void* state, const SoundNodeSettings& settings,
                   const SoundNodeEnvironment& environment) noexcept {
    DelayLineState& line = *ConstructAt<DelayLineState>(state);
    line.capacity = DelayCapacity(settings, environment.mixRate);
    float* buffer = DelayBuffer(line);
    for (uint32 index = 0; index < line.capacity; ++index) {
        buffer[index] = 0.0f;
    }
}

void SetDelaySeconds(DelayLineState& line, double seconds, uint32 rate) noexcept {
    const double frames = (seconds > 0.0 ? seconds : 0.0) * static_cast<double>(rate);
    const auto limit = static_cast<double>(line.capacity - 1);
    line.delay = frames > limit ? limit : frames;
}

// 한 표본: 쓰고(입력 fade-in 이득) 지연만큼 앞 표본을 선형 보간으로 읽는다.
float ProcessDelaySample(DelayLineState& line, float input) noexcept {
    float* buffer = DelayBuffer(line);
    float gain = 1.0f;
    if (line.inputStep > 0.0f) {
        line.inputAttenuation += line.inputStep;
        if (line.inputAttenuation >= 1.0f) {
            line.inputAttenuation = 1.0f;
            line.inputStep = 0.0f;
        }

        gain = line.inputAttenuation > 0.0f ? line.inputAttenuation : 0.0f;
    }

    buffer[line.write] = input * gain;
    const auto whole = static_cast<uint32>(line.delay);
    const auto fraction = static_cast<float>(line.delay - static_cast<double>(whole));
    const uint32 read = (line.write + line.capacity - whole) % line.capacity;
    const uint32 older = (read + line.capacity - 1) % line.capacity;
    const float value = buffer[read] + (buffer[older] - buffer[read]) * fraction;
    line.write = (line.write + 1) % line.capacity;
    return value;
}

// Reset trigger(UE ResetWithFade): 읽을 다음 N(= min(64, 지연 − 1))개를 0으로 줄이고 나머지
// 지연선을 비운 뒤 입력을 N frame 막았다가 올린다. N < 2면 바로 비운다.
void ResetDelayLine(DelayLineState& line) noexcept {
    float* buffer = DelayBuffer(line);
    line.feedback = 0.0f;
    const int32 fade = static_cast<int32>(line.delay) - 1 < DelayResetFadeFrames
                           ? static_cast<int32>(line.delay) - 1
                           : DelayResetFadeFrames;
    if (fade < 2) {
        for (uint32 index = 0; index < line.capacity; ++index) {
            buffer[index] = 0.0f;
        }

        line.write = 0;
        line.inputStep = 0.0f;
        line.inputAttenuation = 1.0f;
        return;
    }

    const auto whole = static_cast<uint32>(line.delay);
    const uint32 read = (line.write + line.capacity - whole) % line.capacity;
    for (uint32 offset = 0; offset < whole; ++offset) {
        const uint32 index = (read + offset) % line.capacity;
        buffer[index] =
            offset < static_cast<uint32>(fade)
                ? buffer[index] * (1.0f - static_cast<float>(offset + 1) / static_cast<float>(fade))
                : 0.0f;
    }

    line.inputStep = 1.0f / static_cast<float>(fade);
    line.inputAttenuation = -1.0f - line.inputStep;
}

void ExecuteDelayNode(void* state, const SoundNodeContext& context) noexcept {
    DelayLineState& line = *static_cast<DelayLineState*>(state);
    const auto timeType = static_cast<SoundPinType>(context.settings->ints[0]);
    const uint32 rate = context.environment->mixRate;
    const float maximum = MaxDelaySeconds(*context.settings);
    const auto clampLevel = [](float value) noexcept {
        return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    };
    const float dry = clampLevel(context.FloatIn(2));
    const float wet = clampLevel(context.FloatIn(3));
    float feedback = context.FloatIn(4);
    feedback = feedback < 0.0f
                   ? 0.0f
                   : (feedback > 1.0f - DelaySmallNumber ? 1.0f - DelaySmallNumber : feedback);
    if (timeType == SoundPinType::Time) {
        const double seconds = context.TimeIn(1);
        SetDelaySeconds(line, seconds > maximum ? maximum : seconds, rate);
    }

    const float* in = context.AudioIn(0);
    const float* times = timeType == SoundPinType::Audio ? context.AudioIn(1) : nullptr;
    float* out = context.AudioOut(0);
    const auto process = [&](uint32 from, uint32 to) noexcept {
        for (uint32 frame = from; frame < to; ++frame) {
            if (times != nullptr) {
                const double seconds = static_cast<double>(times[frame]);
                SetDelaySeconds(line, seconds > maximum ? maximum : seconds, rate);
            }

            // feedback 원천은 섞은 최종 출력이다(UE — dry 포함).
            if (feedback <= DelaySmallNumber) {
                line.feedback = 0.0f;
                out[frame] = wet * ProcessDelaySample(line, in[frame]) + dry * in[frame];
            } else {
                out[frame] = wet * ProcessDelaySample(line, in[frame] + line.feedback * feedback) +
                             dry * in[frame];
                line.feedback = out[frame];
            }
        }
    };

    context.TriggerIn(5).ExecuteBlock(context.frames, process,
                                      [&](uint32 from, uint32 to) noexcept {
                                          ResetDelayLine(line);
                                          process(from, to);
                                      });
}

} // namespace

const SoundNodeType DelayNode{
    "Sound.Delay", 1, &DescribeDelayNode, &DelayNodeStateBytes, &InitDelayNode, &ExecuteDelayNode};

} // namespace rocks::soundgraph::nodes
