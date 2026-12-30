#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// 값 노드 묶음이다(Docs/Design/AudioSystem 3.57.24절 f5a, UE MetasoundValueNode·RandomNode·
// InterpToNode·SampleAndHoldNode). 값 출력은 블록마다 하나다.
namespace rocks::soundgraph::nodes {

namespace {

constexpr int32 DefaultRandomIntMax = 100;
constexpr double DefaultInterpSeconds = 0.1;

bool IsValueNodeType(SoundPinType type) noexcept {
    return type == SoundPinType::Bool || type == SoundPinType::Float || type == SoundPinType::Int;
}

template <class State>
usize ValueStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(State);
}

template <class State>
void ValueStateInit(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<State>(state);
}

// --- Value(Bool·Float·Int — Set·Reset) ---

struct HeldValueState {
    double value = 0.0;
    // String 변형의 값이다(주소 — 3.57.29절).
    const SoundGraphString* text = nullptr;
    bool initialized = false;
};

Result<void> DescribeValue(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsValueNodeType(type) && type != SoundPinType::String) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Set", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("Init Value", type);
    layout.AddInput("Target Value", type);
    layout.AddOutput("On Set", SoundPinType::Trigger);
    layout.AddOutput("On Reset", SoundPinType::Trigger);
    layout.AddOutput("Output Value", type);
    return Result<void>::Success();
}

void ExecuteValue(void* state, const SoundNodeContext& context) noexcept {
    HeldValueState& held = *static_cast<HeldValueState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    const bool text = type == SoundPinType::String;
    if (!held.initialized) {
        held.value = text ? 0.0 : ReadScalar(context, 2, type);
        held.text = text ? context.StringIn(2) : nullptr;
        held.initialized = true;
    }

    TriggerBuffer& onSet = context.TriggerOut(0);
    TriggerBuffer& onReset = context.TriggerOut(1);
    onSet.Clear();
    onReset.Clear();
    // 블록 단위다(UE): Reset 뒤 Set — 둘 다 있으면 Set이 이긴다.
    if (context.TriggerIn(1).IsTriggered()) {
        held.value = text ? 0.0 : ReadScalar(context, 2, type);
        held.text = text ? context.StringIn(2) : nullptr;
    }

    if (context.TriggerIn(0).IsTriggered()) {
        held.value = text ? 0.0 : ReadScalar(context, 3, type);
        held.text = text ? context.StringIn(3) : nullptr;
    }

    const TriggerBuffer& reset = context.TriggerIn(1);
    for (uint32 index = 0; index < reset.count; ++index) {
        onReset.Add(reset.frames[index]);
    }

    const TriggerBuffer& set = context.TriggerIn(0);
    for (uint32 index = 0; index < set.count; ++index) {
        onSet.Add(set.frames[index]);
    }

    if (text) {
        context.StringOut(2) = held.text;
    } else {
        WriteScalar(context, 2, type, held.value);
    }
}

// --- Random(Bool·Float·Int·Time) ---

struct RandomState {
    RandomState(uint64 seed, uint32 node) noexcept
        : stream(seed, SoundNodeRandomStream(node)), instanceSeed(seed), node(node) {
    }

    RandomStream stream;
    uint64 instanceSeed = 0;
    uint32 node = 0;
    SoundSeedTracker tracker;
    double value = 0.0;
    bool initialized = false;
};

bool IsRandomType(SoundPinType type) noexcept {
    return IsValueNodeType(type) || type == SoundPinType::Time;
}

Result<void> DescribeRandom(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsRandomType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Next", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("Seed", SoundPinType::Int, SoundValue::Int(DefaultSoundSeed));
    switch (type) {
    case SoundPinType::Int:
        layout.AddInput("Min", type, SoundValue::Int(0));
        layout.AddInput("Max", type, SoundValue::Int(DefaultRandomIntMax));
        break;
    case SoundPinType::Float:
        layout.AddInput("Min", type, SoundValue::Float(0.0f));
        layout.AddInput("Max", type, SoundValue::Float(1.0f));
        break;
    case SoundPinType::Time:
        layout.AddInput("Min", type, SoundValue::Time(0.0));
        layout.AddInput("Max", type, SoundValue::Time(1.0));
        break;
    default:
        break;
    }

    layout.AddOutput("On Next", SoundPinType::Trigger);
    layout.AddOutput("On Reset", SoundPinType::Trigger);
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

void InitRandom(void* state, const SoundNodeSettings&,
                const SoundNodeEnvironment& environment) noexcept {
    (void)ConstructAt<RandomState>(state, environment.seed, environment.node);
}

// 다음 값이다(UE: Int는 양 끝 포함·min > max면 min, Float·Time은 min + (max − min) × [0, 1)).
double NextRandomValue(RandomState& random, const SoundNodeContext& context,
                       SoundPinType type) noexcept {
    switch (type) {
    case SoundPinType::Bool:
        return random.stream.NextBool() ? 1.0 : 0.0;
    case SoundPinType::Int: {
        const int32 minimum = context.IntIn(3);
        const int32 maximum = context.IntIn(4);
        return static_cast<double>(
            minimum >= maximum ? minimum : random.stream.NextInt32InRange(minimum, maximum));
    }
    default: {
        const double minimum = ReadScalar(context, 3, type);
        const double maximum = ReadScalar(context, 4, type);
        return minimum + (maximum - minimum) * static_cast<double>(random.stream.NextFloat01());
    }
    }
}

void ExecuteRandom(void* state, const SoundNodeContext& context) noexcept {
    RandomState& random = *static_cast<RandomState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    const int32 seed = context.IntIn(2);
    // 생성(처음 블록)·Reset 때 값을 하나 뽑는다 — 첫 Next는 두 번째 값이다(UE와 같다).
    if (!random.initialized) {
        random.tracker.Evaluate(seed, random.stream, random.instanceSeed, random.node);
        random.stream.Reset();
        random.value = NextRandomValue(random, context, type);
        random.initialized = true;
    }

    TriggerBuffer& onNext = context.TriggerOut(0);
    TriggerBuffer& onReset = context.TriggerOut(1);
    onNext.Clear();
    onReset.Clear();
    const auto none = [](uint32, uint32) noexcept {};
    context.TriggerIn(1).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        random.tracker.Evaluate(seed, random.stream, random.instanceSeed, random.node);
        random.stream.Reset();
        random.value = NextRandomValue(random, context, type);
        onReset.Add(frame);
    });
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        random.value = NextRandomValue(random, context, type);
        onNext.Add(frame);
    });
    WriteScalar(context, 2, type, random.value);
}

// --- Interp To(블록마다 한 걸음 — UE FVolumeFader Linear) ---

struct InterpState {
    double alpha = 0.0;
    double target = 0.0;
    double previousTarget = 0.0;
    double elapsed = 0.0;
    double duration = 0.0;
    bool fading = false;
    bool initialized = false;
};

Result<void> DescribeInterpTo(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Interp Time", SoundPinType::Time, SoundValue::Time(DefaultInterpSeconds));
    layout.AddInput("Target", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Value", SoundPinType::Float);
    return Result<void>::Success();
}

void ExecuteInterpTo(void* state, const SoundNodeContext& context) noexcept {
    InterpState& interp = *static_cast<InterpState*>(state);
    const auto target = static_cast<double>(context.FloatIn(1));
    if (!interp.initialized) {
        interp.alpha = target;
        interp.target = target;
        interp.previousTarget = target;
        interp.initialized = true;
    }

    const double step =
        static_cast<double>(context.frames) / static_cast<double>(context.environment->mixRate);
    if (platform::PlatformMath::Abs(target - interp.previousTarget) >
        static_cast<double>(SoundNearlyEqualTolerance)) {
        interp.previousTarget = target;
        const double duration = context.TimeIn(0);
        if (duration <= 0.0) {
            interp.alpha = target;
            interp.fading = false;
        } else {
            // 지금 값에서 새 목표로 이어 간다(UE StartFade).
            interp.target = target;
            interp.duration = duration;
            interp.elapsed = 0.0;
            interp.fading = true;
        }
    }

    if (interp.fading) {
        interp.elapsed += step;
        const double remaining = interp.duration - interp.elapsed;
        // 남은 시간이 없으면 목표다(UE는 남은 시간 0에서 0으로 나눈다 — 무한 걸음이 목표로 잘린다).
        if (remaining <= 0.0) {
            interp.alpha = interp.target;
            interp.fading = false;
        } else {
            const double previous = interp.alpha;
            double next = previous + (interp.target - previous) * step / remaining;
            const double low = previous < interp.target ? previous : interp.target;
            const double high = previous < interp.target ? interp.target : previous;
            next = next < low ? low : (next > high ? high : next);
            interp.alpha = next;
            if (platform::PlatformMath::Abs(next - interp.target) <=
                static_cast<double>(SoundNearlyEqualTolerance)) {
                interp.fading = false;
            }
        }
    }

    context.FloatOut(0) = static_cast<float>(interp.alpha);
}

// --- Sample And Hold(Audio — trigger frame의 표본을 다음 trigger까지) ---

struct HoldState {
    float hold = 0.0f;
    bool initialized = false;
};

Result<void> DescribeSampleAndHold(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Sample And Hold", SoundPinType::Trigger);
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddOutput("On Sample And Hold", SoundPinType::Trigger);
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

void ExecuteSampleAndHold(void* state, const SoundNodeContext& context) noexcept {
    HoldState& hold = *static_cast<HoldState*>(state);
    const float* input = context.AudioIn(1);
    float* output = context.AudioOut(1);
    if (!hold.initialized) {
        hold.hold = input[0];
        hold.initialized = true;
    }

    // 출력 trigger는 입력 trigger 그대로다(UE는 같은 trigger를 다시 묶는다).
    TriggerBuffer& passThrough = context.TriggerOut(0);
    passThrough = context.TriggerIn(0);
    const auto fill = [&](uint32 from, uint32 to) noexcept {
        for (uint32 frame = from; frame < to; ++frame) {
            output[frame] = hold.hold;
        }
    };

    context.TriggerIn(0).ExecuteBlock(context.frames, fill, [&](uint32 from, uint32 to) noexcept {
        hold.hold = input[from];
        fill(from, to);
    });
}

void CarryValue(SoundNodeCarry& carry) noexcept {
    carry.CopyState();
    carry.HoldString(carry.To<HeldValueState>().text);
}

} // namespace

const SoundNodeType ValueNode{"Sound.Value",
                              1,
                              &DescribeValue,
                              &ValueStateBytes<HeldValueState>,
                              &ValueStateInit<HeldValueState>,
                              &ExecuteValue,
                              &CarryValue};
const SoundNodeType RandomNode{"Sound.Random",
                               1,
                               &DescribeRandom,
                               &ValueStateBytes<RandomState>,
                               &InitRandom,
                               &ExecuteRandom,
                               &CopySeededSoundNodeState<RandomState>};
const SoundNodeType InterpToNode{"Sound.InterpTo",
                                 1,
                                 &DescribeInterpTo,
                                 &ValueStateBytes<InterpState>,
                                 &ValueStateInit<InterpState>,
                                 &ExecuteInterpTo,
                                 &CopySoundNodeState};
const SoundNodeType SampleAndHoldNode{"Sound.SampleAndHold",      1,
                                      &DescribeSampleAndHold,     &ValueStateBytes<HoldState>,
                                      &ValueStateInit<HoldState>, &ExecuteSampleAndHold,
                                      &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
