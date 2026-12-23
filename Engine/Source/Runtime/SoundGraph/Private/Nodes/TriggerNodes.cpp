#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// trigger 노드 묶음이다(Docs/Design/AudioSystem 3.57.24절 f5a, UE MetasoundTrigger*Node). UE와 같이
// 노드는 출력 trigger를 비운 뒤 입력 trigger를 입력 순서대로 하나씩(그 입력의 frame 모두) 처리한다
// — frame 순서가 아니다. Rocks trigger 목록은 블록 안 frame만 갖고 같은 frame 중복이
// 없으므로(3.57.3절), 다음 블록으로 넘어가는 trigger(Delay·Pipe·Repeat)는 노드 상태가 쥔다.
namespace rocks::soundgraph::nodes {

namespace {

constexpr uint32 MaxTriggerInputs = 8;
constexpr uint32 MinTriggerVariant = 2;
constexpr uint32 MaxPipePending = 1024;
constexpr double DefaultDelaySeconds = 1.0;
constexpr double DefaultRepeatSeconds = 0.2;
constexpr float DefaultThreshold = 0.85f;
constexpr int32 DefaultIntThreshold = 1;
constexpr int64 NoPendingFrame = -1;

constexpr StringView TriggerInNames[MaxTriggerInputs] = {"In 0", "In 1", "In 2", "In 3",
                                                         "In 4", "In 5", "In 6", "In 7"};
constexpr StringView TriggerOutNames[MaxTriggerInputs] = {"Out 0", "Out 1", "Out 2", "Out 3",
                                                          "Out 4", "Out 5", "Out 6", "Out 7"};
constexpr StringView RouteSetNames[MaxTriggerInputs] = {"Set 0", "Set 1", "Set 2", "Set 3",
                                                        "Set 4", "Set 5", "Set 6", "Set 7"};
constexpr StringView RouteValueNames[MaxTriggerInputs] = {
    "Value 0", "Value 1", "Value 2", "Value 3", "Value 4", "Value 5", "Value 6", "Value 7"};

// UE FEnumTriggerComparisonType·FEnumBufferTriggerType 값이다.
enum class TriggerComparison : int32 {
    Equals = 0,
    NotEquals = 1,
    LessThan = 2,
    GreaterThan = 3,
    LessThanOrEquals = 4,
    GreaterThanOrEquals = 5
};

enum class ThresholdMode : int32 {
    RisingEdge = 0,
    FallingEdge = 1,
    AbsThreshold = 2
};

bool InVariantRange(int32 count, uint32 minimum) noexcept {
    return count >= static_cast<int32>(minimum) && count <= static_cast<int32>(MaxTriggerInputs);
}

usize NoTriggerState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void NoTriggerInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

template <class State>
usize TriggerStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(State);
}

template <class State>
void TriggerStateInit(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<State>(state);
}

// 길이(초)를 frame으로 반올림한다(UE RoundToInt — 0 아래는 0).
int64 RoundSecondsToFrames(double seconds, uint32 rate) noexcept {
    const double frames = seconds * static_cast<double>(rate);
    return frames <= 0.0 ? 0 : static_cast<int64>(platform::PlatformMath::Floor(frames + 0.5));
}

// --- Trigger Accumulate(입력 1–8 — UE TriggerAccumulator) ---

struct AccumulateState {
    bool inputs[MaxTriggerInputs] = {};
    bool fired = false;
};

Result<void> DescribeAccumulate(const SoundNodeSettings& settings,
                                SoundNodeLayout& layout) noexcept {
    if (!InVariantRange(settings.ints[0], 1)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 input = 0; input < settings.ints[0]; ++input) {
        layout.AddInput(TriggerInNames[input], SoundPinType::Trigger);
    }

    layout.AddInput("Auto Reset", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteAccumulate(void* state, const SoundNodeContext& context) noexcept {
    AccumulateState& accumulate = *static_cast<AccumulateState*>(state);
    const auto inputs = static_cast<uint32>(context.settings->ints[0]);
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const bool autoReset = context.BoolIn(inputs);
    // 자동 초기화가 꺼져 있으면 한 번 낸 뒤 Reset까지 잠긴다(UE와 같다).
    if (accumulate.fired && !autoReset) {
        return;
    }

    for (uint32 input = 0; input < inputs; ++input) {
        context.TriggerIn(input).ExecuteBlock(
            context.frames, [](uint32, uint32) noexcept {},
            [&](uint32 frame, uint32) noexcept {
                accumulate.inputs[input] = true;
                for (uint32 other = 0; other < inputs; ++other) {
                    if (!accumulate.inputs[other]) {
                        return;
                    }
                }

                if (autoReset) {
                    for (bool& flag : accumulate.inputs) {
                        flag = false;
                    }

                    accumulate.fired = false;
                }

                if (!accumulate.fired) {
                    out.Add(frame);
                    accumulate.fired = true;
                }
            });
    }
}

// --- Trigger Any(입력 2–8) ---

Result<void> DescribeAny(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (!InVariantRange(settings.ints[0], MinTriggerVariant)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 input = 0; input < settings.ints[0]; ++input) {
        layout.AddInput(TriggerInNames[input], SoundPinType::Trigger);
    }

    layout.AddOutput("Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteAny(void*, const SoundNodeContext& context) noexcept {
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    for (int32 input = 0; input < context.settings->ints[0]; ++input) {
        const TriggerBuffer& in = context.TriggerIn(static_cast<uint32>(input));
        for (uint32 index = 0; index < in.count; ++index) {
            out.Add(in.frames[index]);
        }
    }
}

// --- Trigger Chance(UE TriggerCoin "Trigger Chance") ---

struct ChanceState {
    explicit ChanceState(uint64 seed, uint32 node) noexcept
        : stream(seed, SoundNodeRandomStream(node)), instanceSeed(seed), node(node) {
    }

    RandomStream stream;
    uint64 instanceSeed = 0;
    uint32 node = 0;
    SoundSeedTracker tracker;
};

Result<void> DescribeChance(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("Seed", SoundPinType::Int, SoundValue::Int(DefaultSoundSeed));
    layout.AddInput("Probability", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Heads", SoundPinType::Trigger);
    layout.AddOutput("Tails", SoundPinType::Trigger);
    return Result<void>::Success();
}

void InitChance(void* state, const SoundNodeSettings&,
                const SoundNodeEnvironment& environment) noexcept {
    (void)ConstructAt<ChanceState>(state, environment.seed, environment.node);
}

void ExecuteChance(void* state, const SoundNodeContext& context) noexcept {
    ChanceState& chance = *static_cast<ChanceState*>(state);
    TriggerBuffer& heads = context.TriggerOut(0);
    TriggerBuffer& tails = context.TriggerOut(1);
    heads.Clear();
    tails.Clear();
    const int32 seed = context.IntIn(2);
    if (!chance.tracker.initialized) {
        chance.tracker.Evaluate(seed, chance.stream, chance.instanceSeed, chance.node);
        chance.stream.Reset();
    }

    context.TriggerIn(1).ExecuteBlock(
        context.frames, [](uint32, uint32) noexcept {},
        [&](uint32, uint32) noexcept {
            chance.tracker.Evaluate(seed, chance.stream, chance.instanceSeed, chance.node);
            chance.stream.Reset();
        });
    const float probability = context.FloatIn(3);
    context.TriggerIn(0).ExecuteBlock(
        context.frames, [](uint32, uint32) noexcept {},
        [&](uint32 frame, uint32) noexcept {
            // [0, 1) 값이 확률 아래면 Heads(확률 1 늘 Heads, 0 늘
            // Tails — UE와 같다).
            (chance.stream.NextFloat01() < probability ? heads : tails).Add(frame);
        });
}

// --- Trigger Compare(Bool·Float·Int) ---

Result<void> DescribeCompare(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (type != SoundPinType::Bool && type != SoundPinType::Float && type != SoundPinType::Int) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Compare", SoundPinType::Trigger);
    layout.AddInput("A", type);
    layout.AddInput("B", type);
    layout.AddInput("Type", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(TriggerComparison::Equals)));
    layout.AddOutput("True", SoundPinType::Trigger);
    layout.AddOutput("False", SoundPinType::Trigger);
    return Result<void>::Success();
}

bool CompareValues(double left, double right, int32 mode) noexcept {
    switch (static_cast<TriggerComparison>(mode)) {
    case TriggerComparison::NotEquals:
        return left != right;
    case TriggerComparison::LessThan:
        return left < right;
    case TriggerComparison::GreaterThan:
        return left > right;
    case TriggerComparison::LessThanOrEquals:
        return left <= right;
    case TriggerComparison::GreaterThanOrEquals:
        return left >= right;
    default:
        return left == right;
    }
}

void ExecuteCompare(void*, const SoundNodeContext& context) noexcept {
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    TriggerBuffer& yes = context.TriggerOut(0);
    TriggerBuffer& no = context.TriggerOut(1);
    yes.Clear();
    no.Clear();
    const bool result =
        CompareValues(ReadScalar(context, 1, type), ReadScalar(context, 2, type), context.IntIn(3));
    context.TriggerIn(0).ExecuteBlock(
        context.frames, [](uint32, uint32) noexcept {},
        [&](uint32 frame, uint32) noexcept { (result ? yes : no).Add(frame); });
}

// --- Trigger Control(gate) ---

struct GateState {
    bool open = false;
    bool initialized = false;
};

Result<void> DescribeControl(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Trigger In", SoundPinType::Trigger);
    layout.AddInput("Open", SoundPinType::Trigger);
    layout.AddInput("Close", SoundPinType::Trigger);
    layout.AddInput("Toggle", SoundPinType::Trigger);
    layout.AddInput("Start Closed", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddOutput("Trigger Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteControl(void* state, const SoundNodeContext& context) noexcept {
    GateState& gate = *static_cast<GateState*>(state);
    if (!gate.initialized) {
        gate.open = !context.BoolIn(4);
        gate.initialized = true;
    }

    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    // UE 순서: Open → Close → Toggle → Trigger In(블록 안 gate는 그 뒤 상태).
    const auto none = [](uint32, uint32) noexcept {};
    context.TriggerIn(1).ExecuteBlock(context.frames, none,
                                      [&](uint32, uint32) noexcept { gate.open = true; });
    context.TriggerIn(2).ExecuteBlock(context.frames, none,
                                      [&](uint32, uint32) noexcept { gate.open = false; });
    context.TriggerIn(3).ExecuteBlock(context.frames, none,
                                      [&](uint32, uint32) noexcept { gate.open = !gate.open; });
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        if (gate.open) {
            out.Add(frame);
        }
    });
}

// --- Trigger Counter ---

struct CounterState {
    int32 count = 0;
    float value = 0.0f;
    bool first = true;
    bool initialized = false;
};

Result<void> DescribeCounter(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("Start Value", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Step Size", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Reset Count", SoundPinType::Int, SoundValue::Int(0));
    layout.AddOutput("On Trigger", SoundPinType::Trigger);
    layout.AddOutput("On Reset", SoundPinType::Trigger);
    layout.AddOutput("Count", SoundPinType::Int);
    layout.AddOutput("Value", SoundPinType::Float);
    return Result<void>::Success();
}

void ExecuteCounter(void* state, const SoundNodeContext& context) noexcept {
    CounterState& counter = *static_cast<CounterState*>(state);
    const float start = context.FloatIn(2);
    if (!counter.initialized) {
        counter.value = start;
        counter.initialized = true;
    }

    TriggerBuffer& onTrigger = context.TriggerOut(0);
    TriggerBuffer& onReset = context.TriggerOut(1);
    onTrigger.Clear();
    onReset.Clear();
    const int32 autoReset = context.IntIn(4) > 0 ? context.IntIn(4) : 0;
    const auto none = [](uint32, uint32) noexcept {};
    context.TriggerIn(1).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        counter.count = 0;
        counter.value = start;
        counter.first = true;
        onReset.Add(frame);
    });
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        ++counter.count;
        if (counter.first) {
            // 첫 trigger는 시작 값이다(UE와 같다 — 시작 + 간격이 아니다).
            counter.count = 1;
            counter.value = start;
            counter.first = false;
        } else if (autoReset > 0 && counter.count > autoReset) {
            counter.count = 1;
            counter.value = start;
            onReset.Add(frame);
        } else {
            counter.value += context.FloatIn(3);
        }

        onTrigger.Add(frame);
    });
    context.IntOut(2) = counter.count;
    context.FloatOut(3) = counter.value;
}

// --- Trigger Delay(가장 최근 trigger 하나만 남는다 — UE와 같다) ---

struct DelayState {
    // 다음 블록들에 낼 frame(지금 블록 시작 기준)이다.
    int64 pending = NoPendingFrame;
};

Result<void> DescribeDelay(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("Delay Time", SoundPinType::Time, SoundValue::Time(DefaultDelaySeconds));
    layout.AddOutput("Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteDelay(void* state, const SoundNodeContext& context) noexcept {
    DelayState& delay = *static_cast<DelayState*>(state);
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const auto blockFrames = static_cast<int64>(context.frames);
    if (delay.pending != NoPendingFrame && delay.pending < blockFrames) {
        out.Add(static_cast<uint32>(delay.pending));
        delay.pending = NoPendingFrame;
    }

    const auto none = [](uint32, uint32) noexcept {};
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        const int64 target = static_cast<int64>(frame) +
                             RoundSecondsToFrames(context.TimeIn(2), context.environment->mixRate);
        // 새 trigger가 이 frame 뒤에 기다리던 trigger를 지운다(UE RemoveAfter).
        out.RemoveAfter(frame);
        delay.pending = NoPendingFrame;
        if (target < blockFrames) {
            out.Add(static_cast<uint32>(target));
        } else {
            delay.pending = target;
        }
    });
    context.TriggerIn(1).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        out.RemoveAfter(frame);
        delay.pending = NoPendingFrame;
    });
    if (delay.pending != NoPendingFrame) {
        delay.pending -= blockFrames;
    }
}

// --- Trigger On Threshold(Audio·Float·Int) ---

struct ThresholdState {
    double last = 0.0;
    bool latched = false;
};

Result<void> DescribeOnThreshold(const SoundNodeSettings& settings,
                                 SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (type != SoundPinType::Audio && type != SoundPinType::Float && type != SoundPinType::Int) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("In", type);
    if (type == SoundPinType::Int) {
        layout.AddInput("Threshold", SoundPinType::Int, SoundValue::Int(DefaultIntThreshold));
    } else {
        layout.AddInput("Threshold", SoundPinType::Float, SoundValue::Float(DefaultThreshold));
    }

    layout.AddInput("Type", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(ThresholdMode::RisingEdge)));
    layout.AddOutput("Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

// 한 표본의 넘음 판정이다(UE: 오름 !(prev > t) && cur > t, 내림 !(prev < t) && cur < t, 절댓값은
// 제곱 비교 + 잠금).
bool CrossesThreshold(ThresholdState& state, double previous, double current, double threshold,
                      int32 mode) noexcept {
    switch (static_cast<ThresholdMode>(mode)) {
    case ThresholdMode::FallingEdge:
        return !(previous < threshold) && current < threshold;
    case ThresholdMode::AbsThreshold: {
        const double square = current * current;
        const double limit = threshold * threshold;
        if (square > limit && !state.latched) {
            state.latched = true;
            return true;
        }

        if (square < limit && state.latched) {
            state.latched = false;
        }

        return false;
    }
    default:
        return !(previous > threshold) && current > threshold;
    }
}

void ExecuteOnThreshold(void* state, const SoundNodeContext& context) noexcept {
    ThresholdState& threshold = *static_cast<ThresholdState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const double limit =
        type == SoundPinType::Int ? static_cast<double>(context.IntIn(1)) : context.FloatIn(1);
    const int32 mode = context.IntIn(2);
    if (type == SoundPinType::Audio) {
        const float* samples = context.AudioIn(0);
        double previous = threshold.last;
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            const double current = static_cast<double>(samples[frame]);
            if (CrossesThreshold(threshold, previous, current, limit, mode)) {
                out.Add(frame);
            }

            previous = current;
        }

        threshold.last = previous;
        return;
    }

    // 값 변형은 블록마다 한 번(frame 0)이다.
    const double current = ReadScalar(context, 0, type);
    if (CrossesThreshold(threshold, threshold.last, current, limit, mode)) {
        out.Add(0);
    }

    threshold.last = current;
}

// --- Trigger On Value Change(Bool·Float·Int) ---

struct ValueChangeState {
    double previous = 0.0;
    bool initialized = false;
};

Result<void> DescribeOnValueChange(const SoundNodeSettings& settings,
                                   SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    switch (type) {
    case SoundPinType::Bool:
        layout.AddInput("Value", type, SoundValue::Bool(true));
        break;
    case SoundPinType::Float:
        layout.AddInput("Value", type, SoundValue::Float(1.0f));
        break;
    case SoundPinType::Int:
        layout.AddInput("Value", type, SoundValue::Int(1));
        break;
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddOutput("Trigger", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteOnValueChange(void* state, const SoundNodeContext& context) noexcept {
    ValueChangeState& change = *static_cast<ValueChangeState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const double value = ReadScalar(context, 0, type);
    // 처음 값은 trigger 없이 기억한다(UE 생성 때 값).
    if (!change.initialized) {
        change.previous = value;
        change.initialized = true;
        return;
    }

    const bool equal = type == SoundPinType::Float
                           ? platform::PlatformMath::Abs(value - change.previous) <=
                                 static_cast<double>(SoundNearlyEqualTolerance)
                           : value == change.previous;
    if (!equal) {
        change.previous = value;
        out.Add(0);
    }
}

// --- Trigger Once ---

Result<void> DescribeOnce(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Trigger In", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("Start Closed", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Trigger Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteOnce(void* state, const SoundNodeContext& context) noexcept {
    GateState& gate = *static_cast<GateState*>(state);
    if (!gate.initialized) {
        gate.open = !context.BoolIn(2);
        gate.initialized = true;
    }

    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const auto none = [](uint32, uint32) noexcept {};
    // UE 순서: Trigger In → Reset(같은 블록의 Reset은 다음 블록부터 연다).
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        if (gate.open) {
            gate.open = false;
            out.Add(frame);
        }
    });
    context.TriggerIn(1).ExecuteBlock(context.frames, none,
                                      [&](uint32, uint32) noexcept { gate.open = true; });
}

// --- Trigger Pipe(trigger마다 따로 늦춘다) ---

struct PipeState {
    // 낼 frame(지금 블록 시작 기준)이다.
    int64 pending[MaxPipePending] = {};
    uint32 count = 0;
};

void RemovePipeAt(PipeState& pipe, uint32 index) noexcept {
    pipe.pending[index] = pipe.pending[pipe.count - 1];
    --pipe.count;
}

void ExecutePipe(void* state, const SoundNodeContext& context) noexcept {
    PipeState& pipe = *static_cast<PipeState*>(state);
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const auto blockFrames = static_cast<int64>(context.frames);
    const auto none = [](uint32, uint32) noexcept {};
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        const double seconds = context.TimeIn(2) > 0.0 ? context.TimeIn(2) : 0.0;
        // UE와 같이 버림이고 같은 frame은 하나다(AddUnique).
        const int64 target =
            static_cast<int64>(frame) +
            static_cast<int64>(seconds * static_cast<double>(context.environment->mixRate));
        for (uint32 index = 0; index < pipe.count; ++index) {
            if (pipe.pending[index] == target) {
                return;
            }
        }

        // 용량을 넘는 trigger는 버린다(UE는 무한 목록 — 3.57.24절 한계).
        if (pipe.count < MaxPipePending) {
            pipe.pending[pipe.count++] = target;
        }
    });
    context.TriggerIn(1).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        // 다음 블록들에서 frame 뒤에 낼 것만 지운다(UE와 같다 — 이번 블록 것은 남는다).
        for (uint32 index = pipe.count; index > 0; --index) {
            if (pipe.pending[index - 1] - blockFrames >= static_cast<int64>(frame)) {
                RemovePipeAt(pipe, index - 1);
            }
        }
    });
    for (uint32 index = pipe.count; index > 0; --index) {
        const int64 remaining = pipe.pending[index - 1] - blockFrames;
        if (remaining >= 0) {
            pipe.pending[index - 1] = remaining;
        } else {
            out.Add(static_cast<uint32>(pipe.pending[index - 1]));
            RemovePipeAt(pipe, index - 1);
        }
    }
}

// --- Trigger Repeat ---

struct RepeatState {
    double counter = 0.0;
    int32 repeats = 0;
    bool enabled = false;
    // 블록 끝 frame(= B)에 떨어진 trigger를 다음 블록 frame 0에 낸다(UE 이월).
    bool carry = false;
};

Result<void> DescribeRepeat(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Start", SoundPinType::Trigger);
    layout.AddInput("Stop", SoundPinType::Trigger);
    layout.AddInput("Period", SoundPinType::Time, SoundValue::Time(DefaultRepeatSeconds));
    layout.AddInput("Num Repeats", SoundPinType::Int, SoundValue::Int(0));
    layout.AddOutput("Repeat Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteRepeat(void* state, const SoundNodeContext& context) noexcept {
    RepeatState& repeat = *static_cast<RepeatState*>(state);
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    if (repeat.carry) {
        out.Add(0);
        repeat.carry = false;
    }

    const auto none = [](uint32, uint32) noexcept {};
    // UE 순서: Start(위치와 상관없이 이 블록 frame 0부터) → Stop.
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32, uint32) noexcept {
        repeat.enabled = true;
        repeat.counter = 0.0;
        repeat.repeats = 0;
    });
    context.TriggerIn(1).ExecuteBlock(context.frames, none,
                                      [&](uint32, uint32) noexcept { repeat.enabled = false; });
    if (!repeat.enabled) {
        return;
    }

    const double period = context.TimeIn(2) * static_cast<double>(context.environment->mixRate);
    const double step = period > 1.0 ? period : 1.0;
    const auto blockFrames = static_cast<double>(context.frames);
    const int32 limit = context.IntIn(3);
    while (repeat.counter <= blockFrames) {
        if (limit != 0 && repeat.repeats >= limit) {
            repeat.enabled = false;
            break;
        }

        const auto frame = static_cast<uint32>(platform::PlatformMath::Floor(repeat.counter + 0.5));
        if (frame < context.frames) {
            out.Add(frame);
        } else {
            repeat.carry = true;
        }

        repeat.counter += step;
        ++repeat.repeats;
    }

    repeat.counter -= blockFrames;
}

// --- Trigger Route(Int·Float·Time·Bool·Audio × 입력 2–8) ---

struct RouteState {
    uint32 current = 0;
};

bool IsRouteType(SoundPinType type) noexcept {
    return type == SoundPinType::Int || type == SoundPinType::Float || type == SoundPinType::Time ||
           type == SoundPinType::Bool || type == SoundPinType::Audio;
}

Result<void> DescribeRoute(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsRouteType(type) || !InVariantRange(settings.ints[1], MinTriggerVariant)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 input = 0; input < settings.ints[1]; ++input) {
        layout.AddInput(RouteSetNames[input], SoundPinType::Trigger);
        layout.AddInput(RouteValueNames[input], type);
    }

    layout.AddOutput("On Set", SoundPinType::Trigger);
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

void ExecuteRoute(void* state, const SoundNodeContext& context) noexcept {
    RouteState& route = *static_cast<RouteState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    TriggerBuffer& onSet = context.TriggerOut(0);
    onSet.Clear();
    const auto none = [](uint32, uint32) noexcept {};
    for (int32 input = 0; input < context.settings->ints[1]; ++input) {
        context.TriggerIn(static_cast<uint32>(input) * 2)
            .ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
                route.current = static_cast<uint32>(input);
                onSet.Add(frame);
            });
    }

    // 고른 입력 값을 블록마다 복사한다(마지막으로 trigger된 입력 번호가 이긴다 — UE와 같다).
    CopyPinValue(context, route.current * 2 + 1, 1, type);
}

// --- Trigger Select(출력 2–8) ---

Result<void> DescribeSelect(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (!InVariantRange(settings.ints[0], MinTriggerVariant)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("In", SoundPinType::Trigger);
    layout.AddInput("Index", SoundPinType::Int, SoundValue::Int(1));
    for (int32 output = 0; output < settings.ints[0]; ++output) {
        layout.AddOutput(TriggerOutNames[output], SoundPinType::Trigger);
    }

    return Result<void>::Success();
}

void ExecuteSelect(void*, const SoundNodeContext& context) noexcept {
    const int32 outputs = context.settings->ints[0];
    for (int32 output = 0; output < outputs; ++output) {
        context.TriggerOut(static_cast<uint32>(output)).Clear();
    }

    const int32 index = context.IntIn(1);
    context.TriggerIn(0).ExecuteBlock(
        context.frames, [](uint32, uint32) noexcept {},
        [&](uint32 frame, uint32) noexcept {
            if (index >= 0 && index < outputs) {
                context.TriggerOut(static_cast<uint32>(index)).Add(frame);
            }
        });
}

// --- Trigger Sequence(출력 2–8) ---

Result<void> DescribeSequence(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (!InVariantRange(settings.ints[0], MinTriggerVariant)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("In", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("Loop", SoundPinType::Bool, SoundValue::Bool(true));
    for (int32 output = 0; output < settings.ints[0]; ++output) {
        layout.AddOutput(TriggerOutNames[output], SoundPinType::Trigger);
    }

    return Result<void>::Success();
}

void ExecuteSequence(void* state, const SoundNodeContext& context) noexcept {
    RouteState& sequence = *static_cast<RouteState*>(state);
    const auto outputs = static_cast<uint32>(context.settings->ints[0]);
    for (uint32 output = 0; output < outputs; ++output) {
        context.TriggerOut(output).Clear();
    }

    const bool loop = context.BoolIn(2);
    const auto none = [](uint32, uint32) noexcept {};
    context.TriggerIn(1).ExecuteBlock(context.frames, none,
                                      [&](uint32, uint32) noexcept { sequence.current = 0; });
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        if (sequence.current < outputs) {
            context.TriggerOut(sequence.current).Add(frame);
            ++sequence.current;
        }

        if (loop && sequence.current >= outputs) {
            sequence.current = 0;
        }
    });
}

// --- Trigger Toggle ---

struct ToggleState {
    bool value = false;
    bool initialized = false;
};

Result<void> DescribeToggle(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("On", SoundPinType::Trigger);
    layout.AddInput("Off", SoundPinType::Trigger);
    layout.AddInput("Init", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Out", SoundPinType::Trigger);
    layout.AddOutput("Value", SoundPinType::Bool);
    return Result<void>::Success();
}

void ExecuteToggle(void* state, const SoundNodeContext& context) noexcept {
    ToggleState& toggle = *static_cast<ToggleState*>(state);
    if (!toggle.initialized) {
        toggle.value = context.BoolIn(2);
        toggle.initialized = true;
    }

    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const auto none = [](uint32, uint32) noexcept {};
    // UE 순서: On → Off(같은 블록이면 Off가 이긴다).
    context.TriggerIn(0).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        toggle.value = true;
        out.Add(frame);
    });
    context.TriggerIn(1).ExecuteBlock(context.frames, none, [&](uint32 frame, uint32) noexcept {
        toggle.value = false;
        out.Add(frame);
    });
    context.BoolOut(1) = toggle.value;
}

// --- Trigger On NaN(UE DebugTriggerOnNan — NaN·±Inf) ---

struct NanState {
    bool fired = false;
};

Result<void> DescribeOnNan(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Audio In", SoundPinType::Audio);
    layout.AddInput("Trigger Once", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Trigger Out", SoundPinType::Trigger);
    return Result<void>::Success();
}

void ExecuteOnNan(void* state, const SoundNodeContext& context) noexcept {
    NanState& nan = *static_cast<NanState*>(state);
    TriggerBuffer& out = context.TriggerOut(0);
    out.Clear();
    const bool once = context.BoolIn(1);
    const float* samples = context.AudioIn(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        if (once && nan.fired) {
            return;
        }

        if (!platform::PlatformMath::IsFinite(samples[frame])) {
            out.Add(frame);
            nan.fired = true;
        }
    }
}

} // namespace

const SoundNodeType TriggerAccumulateNode{"Sound.TriggerAccumulate",
                                          1,
                                          &DescribeAccumulate,
                                          &TriggerStateBytes<AccumulateState>,
                                          &TriggerStateInit<AccumulateState>,
                                          &ExecuteAccumulate,
                                          &CopySoundNodeState};
const SoundNodeType TriggerAnyNode{
    "Sound.TriggerAny", 1,           &DescribeAny,       &NoTriggerState,
    &NoTriggerInit,     &ExecuteAny, &CopySoundNodeState};
const SoundNodeType TriggerChanceNode{"Sound.TriggerChance",
                                      1,
                                      &DescribeChance,
                                      &TriggerStateBytes<ChanceState>,
                                      &InitChance,
                                      &ExecuteChance,
                                      &CopySeededSoundNodeState<ChanceState>};
const SoundNodeType TriggerCompareNode{
    "Sound.TriggerCompare", 1, &DescribeCompare, &NoTriggerState, &NoTriggerInit, &ExecuteCompare,
    &CopySoundNodeState};
const SoundNodeType TriggerControlNode{"Sound.TriggerControl",
                                       1,
                                       &DescribeControl,
                                       &TriggerStateBytes<GateState>,
                                       &TriggerStateInit<GateState>,
                                       &ExecuteControl,
                                       &CopySoundNodeState};
const SoundNodeType TriggerCounterNode{"Sound.TriggerCounter",
                                       1,
                                       &DescribeCounter,
                                       &TriggerStateBytes<CounterState>,
                                       &TriggerStateInit<CounterState>,
                                       &ExecuteCounter,
                                       &CopySoundNodeState};
const SoundNodeType TriggerDelayNode{"Sound.TriggerDelay",
                                     1,
                                     &DescribeDelay,
                                     &TriggerStateBytes<DelayState>,
                                     &TriggerStateInit<DelayState>,
                                     &ExecuteDelay,
                                     &CopySoundNodeState};
const SoundNodeType TriggerOnThresholdNode{"Sound.TriggerOnThreshold",
                                           1,
                                           &DescribeOnThreshold,
                                           &TriggerStateBytes<ThresholdState>,
                                           &TriggerStateInit<ThresholdState>,
                                           &ExecuteOnThreshold,
                                           &CopySoundNodeState};
const SoundNodeType TriggerOnValueChangeNode{"Sound.TriggerOnValueChange",
                                             1,
                                             &DescribeOnValueChange,
                                             &TriggerStateBytes<ValueChangeState>,
                                             &TriggerStateInit<ValueChangeState>,
                                             &ExecuteOnValueChange,
                                             &CopySoundNodeState};
const SoundNodeType TriggerOnceNode{"Sound.TriggerOnce",
                                    1,
                                    &DescribeOnce,
                                    &TriggerStateBytes<GateState>,
                                    &TriggerStateInit<GateState>,
                                    &ExecuteOnce,
                                    &CopySoundNodeState};
const SoundNodeType TriggerPipeNode{"Sound.TriggerPipe",
                                    1,
                                    &DescribeDelay,
                                    &TriggerStateBytes<PipeState>,
                                    &TriggerStateInit<PipeState>,
                                    &ExecutePipe,
                                    &CopySoundNodeState};
const SoundNodeType TriggerRepeatNode{"Sound.TriggerRepeat",
                                      1,
                                      &DescribeRepeat,
                                      &TriggerStateBytes<RepeatState>,
                                      &TriggerStateInit<RepeatState>,
                                      &ExecuteRepeat,
                                      &CopySoundNodeState};
const SoundNodeType TriggerRouteNode{"Sound.TriggerRoute",
                                     1,
                                     &DescribeRoute,
                                     &TriggerStateBytes<RouteState>,
                                     &TriggerStateInit<RouteState>,
                                     &ExecuteRoute,
                                     &CopySoundNodeState};
const SoundNodeType TriggerSelectNode{
    "Sound.TriggerSelect", 1, &DescribeSelect, &NoTriggerState, &NoTriggerInit, &ExecuteSelect,
    &CopySoundNodeState};
const SoundNodeType TriggerSequenceNode{"Sound.TriggerSequence",
                                        1,
                                        &DescribeSequence,
                                        &TriggerStateBytes<RouteState>,
                                        &TriggerStateInit<RouteState>,
                                        &ExecuteSequence,
                                        &CopySoundNodeState};
const SoundNodeType TriggerToggleNode{"Sound.TriggerToggle",
                                      1,
                                      &DescribeToggle,
                                      &TriggerStateBytes<ToggleState>,
                                      &TriggerStateInit<ToggleState>,
                                      &ExecuteToggle,
                                      &CopySoundNodeState};
const SoundNodeType TriggerOnNanNode{"Sound.TriggerOnNan",
                                     1,
                                     &DescribeOnNan,
                                     &TriggerStateBytes<NanState>,
                                     &TriggerStateInit<NanState>,
                                     &ExecuteOnNan,
                                     &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
