#include "DelayLine.h"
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

constexpr float DefaultMaxDelaySeconds = 5.0f;
constexpr double DefaultDelayLineSeconds = 1.0;
// UE SMALL_NUMBER(feedback 상한 1 − ε)다.
constexpr float DelaySmallNumber = 1.0e-8f;

// 지연선(공용 DelayLine.h)과 되먹임 값이다. 지연선 표본이 뒤따른다.
struct DelayNodeState {
    DelayLine line;
    float feedback = 0.0f;
};

float MaxDelaySeconds(const SoundNodeSettings& settings) noexcept {
    return DelayLineMaxSeconds(settings.floats[0], DefaultMaxDelaySeconds);
}

uint32 DelayCapacity(const SoundNodeSettings& settings, uint32 rate) noexcept {
    return DelayLineCapacity(static_cast<double>(MaxDelaySeconds(settings)), rate);
}

float* DelaySamples(DelayNodeState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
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
    return sizeof(DelayNodeState) +
           static_cast<usize>(DelayCapacity(settings, environment.mixRate)) * sizeof(float);
}

void InitDelayNode(void* state, const SoundNodeSettings& settings,
                   const SoundNodeEnvironment& environment) noexcept {
    DelayNodeState& delay = *ConstructAt<DelayNodeState>(state);
    InitDelayLine(delay.line, DelaySamples(delay), DelayCapacity(settings, environment.mixRate));
}

void ExecuteDelayNode(void* state, const SoundNodeContext& context) noexcept {
    DelayNodeState& delay = *static_cast<DelayNodeState*>(state);
    DelayLine& line = delay.line;
    float* samples = DelaySamples(delay);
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
        SetDelayLineSeconds(line, seconds > maximum ? maximum : seconds, rate);
    }

    const float* in = context.AudioIn(0);
    const float* times = timeType == SoundPinType::Audio ? context.AudioIn(1) : nullptr;
    float* out = context.AudioOut(0);
    const auto process = [&](uint32 from, uint32 to) noexcept {
        for (uint32 frame = from; frame < to; ++frame) {
            if (times != nullptr) {
                const double seconds = static_cast<double>(times[frame]);
                SetDelayLineSeconds(line, seconds > maximum ? maximum : seconds, rate);
            }

            // feedback 원천은 섞은 최종 출력이다(UE — dry 포함).
            if (feedback <= DelaySmallNumber) {
                delay.feedback = 0.0f;
                out[frame] = wet * ProcessDelayLine(line, samples, in[frame]) + dry * in[frame];
            } else {
                out[frame] =
                    wet * ProcessDelayLine(line, samples, in[frame] + delay.feedback * feedback) +
                    dry * in[frame];
                delay.feedback = out[frame];
            }
        }
    };

    context.TriggerIn(5).ExecuteBlock(context.frames, process,
                                      [&](uint32 from, uint32 to) noexcept {
                                          delay.feedback = 0.0f;
                                          ResetDelayLineWithFade(line, samples);
                                          process(from, to);
                                      });
}

} // namespace

const SoundNodeType DelayNode{"Sound.Delay",      1,
                              &DescribeDelayNode, &DelayNodeStateBytes,
                              &InitDelayNode,     &ExecuteDelayNode,
                              &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
