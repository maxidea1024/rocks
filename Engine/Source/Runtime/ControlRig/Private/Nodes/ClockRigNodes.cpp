#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <Core/Math/MathUtility.h>

// 시간을 세고, 때가 되면 바뀌는 노드다(Docs/Design/ControlRig 14.3절).
namespace rocks::rig_nodes {

namespace clock_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin SpeedPin = RigInputPin("Speed", Type::Float, 1.0);
constexpr RigNodePin DurationPin = RigInputPin("Duration", Type::Float, 1.0);
constexpr RigNodePin BoolResultPin = RigOutputPin("Result", Type::Bool);

constexpr RigNodePin TimePins[] = {SpeedPin, RigOutputPin("Time", Type::Float)};
constexpr RigNodePin LoopPins[] = {
    SpeedPin,
    DurationPin,
    RigInputPin("Normalize", Type::Bool),
    RigOutputPin("Absolute", Type::Float),
    RigOutputPin("Relative", Type::Float),
    Labeled(RigOutputPin("FlipFlop", Type::Float), "Flip Flop"),
    RigOutputPin("Even", Type::Bool),
};
constexpr RigNodePin TimerPins[] = {
    DurationPin,
    SpeedPin,
    RigInputPin("Repeats", Type::Bool),
    RigInputPin("Reset", Type::Bool),
    RigOutputPin("Time", Type::Float),
    RigOutputPin("Ratio", Type::Float),
    Labeled(RigOutputPin("JustStarted", Type::Bool), "Just Started"),
    Labeled(RigOutputPin("JustFinished", Type::Bool), "Just Finished"),
    Labeled(RigOutputPin("IsRunning", Type::Bool), "Is Running"),
};
constexpr RigNodePin ToggledPins[] = {RigInputPin("Value", Type::Bool), BoolResultPin};
constexpr RigNodePin FlipFlopPins[] = {RigInputPin("Start", Type::Bool), DurationPin,
                                       BoolResultPin};
constexpr RigNodePin OncePins[] = {RigInputPin("Duration", Type::Float), BoolResultPin};

struct TimeState {
    double time;
    bool hasStarted;
};

struct LoopState {
    double absolute;
    double relative;
    // 지난 바퀴의 수가 홀수인지다.
    bool isOdd;
    bool hasStarted;
};

struct TimerState {
    double time;
    // 시간이 흐르기 시작했는지다. Reset도 시작한 실행이다.
    bool hasStarted;
    // 지난 Reset 뒤로 센 적이 있는지다.
    bool isCounting;
    bool isFinished;
    // 되풀이해서 다시 시작했고, 그 뒤로 아직 시간이 흐르지 않았는지다.
    bool hasWrapped;
};

struct ToggledState {
    bool hasValue;
    bool value;
};

// 지난 시간과, 뒤집힌 횟수가 홀수인지다.
struct FlipFlopState {
    double elapsed;
    bool isFlipped;
    bool hasStarted;
};

// 시작하는 실행이면 0이고 시작한 것으로 적는다. 그 실행의 지난 시간은 이 노드가 돌기 전의 것이다.
// 틀린 입력으로 끝난 실행은 시작이 아니므로 입력을 다 읽은 뒤에 부른다.
double PassedSeconds(const RigNodeContext& context, bool& hasStarted) noexcept {
    const double passed = hasStarted ? context.DeltaSeconds() : 0.0;
    hasStarted = true;
    return passed;
}

// time을 0과 duration 사이로 감고, 넘어간 횟수가 홀수면 isOdd를 뒤집는다. duration은 0보다 크다.
void WrapTime(double duration, double& time, bool& isOdd) noexcept {
    const double turns = math::Floor(time / duration);
    // 큰 수에서 뺄 때 생기는 어긋남이 범위를 벗어나지 않게 한다.
    time = math::Clamp(time - turns * duration, 0.0, duration);
    isOdd = isOdd != (math::Abs(math::Fmod(turns, 2.0)) > 0.5);
}

void EvaluateTime(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    TimeState& state = context.State<TimeState>();
    double speed = 0.0;
    if (!ReadFinite(context, inputs[0], speed)) {
        return;
    }

    const double next = state.time + speed * PassedSeconds(context, state.hasStarted);
    WriteNumber(context, next, false, outputs[0]);
    state.time = math::IsFinite(next) ? next : state.time;
}

void EvaluateLoop(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    LoopState& state = context.State<LoopState>();
    double speed = 0.0;
    double duration = 0.0;
    if (!ReadFinite(context, inputs[0], speed) || !ReadFinite(context, inputs[1], duration)) {
        return;
    }

    const double step = speed * PassedSeconds(context, state.hasStarted);
    LoopState next = state;
    next.absolute += step;
    next.relative += step;
    if (!math::IsFinite(next.absolute) || !math::IsFinite(next.relative / duration)) {
        if (duration > 0.0) {
            context.Fail(RigNodeError::NotFinite);
            return;
        }
    }

    if (duration <= 0.0) {
        outputs[3].Get<bool>() = true;
        return;
    }

    WrapTime(duration, next.relative, next.isOdd);
    // 멈춘 동안 Duration을 바꿔도 앞의 시간은 그대로 둔다.
    if (step != 0.0) {
        state = next;
    }

    const double unit = inputs[2].Get<bool>() ? duration : 1.0;
    outputs[0].Get<double>() = next.absolute;
    outputs[1].Get<double>() = next.relative / unit;
    outputs[2].Get<double>() = (next.isOdd ? duration - next.relative : next.relative) / unit;
    outputs[3].Get<bool>() = !next.isOdd;
}

void EvaluateTimer(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    TimerState& state = context.State<TimerState>();
    double duration = 0.0;
    double speed = 0.0;
    if (!ReadFinite(context, inputs[0], duration) || !ReadFinite(context, inputs[1], speed)) {
        return;
    }

    if (inputs[3].Get<bool>()) {
        state = TimerState{0.0, true, false, false, false};
        return;
    }

    const bool isStarting = !state.isCounting;
    const bool repeats = inputs[2].Get<bool>() && duration > 0.0;
    const double passed = PassedSeconds(context, state.hasStarted);
    const bool isRestarting = state.hasWrapped && passed > 0.0;
    bool isFinishing = false;
    state.isCounting = true;
    state.hasWrapped = state.hasWrapped && !isRestarting;
    if (!state.isFinished && (isStarting || passed > 0.0)) {
        state.time += math::Max(speed, 0.0) * passed;
        isFinishing = state.time >= duration;
        if (isFinishing && repeats) {
            // 아주 큰 속도는 나머지가 없다.
            const double rest = math::Fmod(state.time, duration);
            state.time = math::IsFinite(rest) ? rest : 0.0;
            state.hasWrapped = true;
        } else {
            state.isFinished = isFinishing;
        }
    }

    const double length = math::Max(duration, 0.0);
    const double time = state.isFinished ? length : math::Min(state.time, length);
    outputs[0].Get<double>() = time;
    outputs[1].Get<double>() = length > 0.0 ? time / length : 1.0;
    outputs[2].Get<bool>() = isStarting || isRestarting;
    outputs[3].Get<bool>() = isFinishing;
    outputs[4].Get<bool>() = !state.isFinished;
}

void EvaluateToggled(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    ToggledState& state = context.State<ToggledState>();
    const bool value = inputs[0].Get<bool>();
    if (!state.hasValue) {
        state = ToggledState{true, value};
    } else if (context.DeltaSeconds() > 0.0) {
        outputs[0].Get<bool>() = value != state.value;
        state.value = value;
    }
}

void EvaluateFlipFlop(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    FlipFlopState& state = context.State<FlipFlopState>();
    double duration = 0.0;
    if (!ReadFinite(context, inputs[1], duration)) {
        return;
    }

    const double passed = PassedSeconds(context, state.hasStarted);
    if (passed > 0.0) {
        if (duration > 0.0) {
            state.elapsed += passed;
            if (math::IsFinite(state.elapsed / duration)) {
                WrapTime(duration, state.elapsed, state.isFlipped);
            } else {
                state.elapsed = 0.0;
            }
        } else {
            state.elapsed = 0.0;
            state.isFlipped = !state.isFlipped;
        }
    }

    outputs[0].Get<bool>() = inputs[0].Get<bool>() != state.isFlipped;
}

void EvaluateOnce(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    TimeState& state = context.State<TimeState>();
    double duration = 0.0;
    if (!ReadFinite(context, inputs[0], duration)) {
        return;
    }

    const bool isStarting = !state.hasStarted;
    state.time += PassedSeconds(context, state.hasStarted);
    outputs[0].Get<bool>() = isStarting || state.time < duration;
}

constexpr StringView Category = "Simulation|Time";

template <typename State>
constexpr RigNodeType Counting(StringView key, StringView displayName, Span<const RigNodePin> pins,
                               RigEvaluateFn evaluate, RigStateUse use, StringView keywords,
                               StringView tooltip) noexcept {
    return WithState<State>(
        ChangingOverTime(PureNode(key, displayName, Category, pins, evaluate, keywords, tooltip)),
        use);
}

constexpr RigNodeType Nodes[] = {
    Counting<TimeState>("Rig.AccumulatedTime", "Accumulated Time", TimePins, &EvaluateTime,
                        RigStateUse::Continuous, "Timeline Clock Elapsed Seconds",
                        "Counts seconds from 0, multiplied by Speed. Changing Speed does not make "
                        "the time jump."),
    Counting<LoopState>(
        "Rig.TimeLoop", "Time Loop", LoopPins, &EvaluateLoop, RigStateUse::Continuous,
        "Repeat Cycle Ping Pong Phase",
        "Counts time and starts again every Duration seconds. Relative goes from 0 to Duration, "
        "and Flip Flop goes up and then back down. Turn on Normalize to get both from 0 to 1."),
    Counting<TimerState>(
        "Rig.Timer", "Timer", TimerPins, &EvaluateTimer, RigStateUse::Continuous,
        "Countdown Delay Wait Alarm",
        "Counts up to Duration and stops. Just Finished is true for one update. Repeats starts "
        "again right away. The timer waits at 0 while Reset is true."),
    Counting<ToggledState>("Rig.Toggled", "Toggled", ToggledPins, &EvaluateToggled,
                           RigStateUse::Kept, "Changed Edge Switched Bool",
                           "Returns true on the update in which Value changes."),
    Counting<FlipFlopState>(
        "Rig.FlipFlop", "Flip Flop", FlipFlopPins, &EvaluateFlipFlop, RigStateUse::Kept,
        "Alternate Blink Switch Toggle",
        "Starts at Start and flips every Duration seconds. If Duration is 0, it flips on every "
        "update, so the result depends on the frame rate."),
    Counting<TimeState>(
        "Rig.Once", "Once", OncePins, &EvaluateOnce, RigStateUse::Kept,
        "Run Once First Update Initialize Setup",
        "Returns true for Duration seconds from the first update. If Duration is 0, only the "
        "first update is true. Use it with Branch to run something once."),
};

} // namespace

} // namespace clock_rig_nodes_file

Span<const RigNodeType> ClockNodes() noexcept {
    return clock_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
