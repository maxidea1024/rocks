#include "AnimationGraphCallTestScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.h>
#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Core/Math/MathUtility.h>

#include <TestSupport/NFailAllocator.h>

#include <Base/InitializerList.h>

// 진단이 읽는 전이와 값이다(Docs/Design/AnimationGraph 21.7.2절). 시간은 모두 이진 소수다.
namespace animation_graph_transition_trace_tests {

using namespace animation_graph_play_test;

// steps의 first부터 count개가 expected와 같다.
bool IsPath(const AnimationGraphTrace& trace, uint32 first, uint32 count,
            std::initializer_list<uint32> expected) noexcept {
    if (count != expected.size() || first + count > trace.steps.Size()) {
        return false;
    }

    uint32 index = first;
    for (const uint32 step : expected) {
        if (trace.steps[index++] != step) {
            return false;
        }
    }

    return true;
}

bool IsActivePath(const AnimationGraphTrace& trace, uint32 index,
                  std::initializer_list<uint32> expected) noexcept {
    const AnimationTracedTransition& transition = trace.transitions[index];
    return IsPath(trace, transition.firstStep, transition.stepCount, expected);
}

bool IsLastPath(const AnimationGraphTrace& trace, uint32 machine,
                std::initializer_list<uint32> expected) noexcept {
    const AnimationTracedMachine& traced = trace.machines[machine];
    return IsPath(trace, traced.firstStep, traced.stepCount, expected);
}

// 보이지 않는 상태면 음수다.
float TracedWeight(const AnimationGraphTrace& trace, uint32 state) noexcept {
    for (const AnimationTracedState& shown : trace.states) {
        if (shown.state == state) {
            return shown.weight;
        }
    }

    return -1.0f;
}

// A → B → C이고 1초 동안 고르게 섞는다.
struct ChainScene : MachineScene {
    explicit ChainScene(const TransitionOptions& options = {}) noexcept : trace(Memory()) {
        toB = Switch("ToB");
        toC = Switch("ToC");
        const uint32 a = Hold("A", 0.0f);
        const uint32 b = Hold("B", 8.0f);
        const uint32 c = Hold("C", 16.0f);
        (void)machine.Go(a, b, toB, options);
        (void)machine.Go(b, c, toC, options);
    }

    void AdvanceAndTrace(double seconds) noexcept {
        CHECK(Advance(seconds) && graph->CollectTrace(trace));
    }

    AnimationValueRef toB;
    AnimationValueRef toC;
    AnimationGraphTrace trace;
};

TEST(AnimationGraphTransitionTrace_OneTransition) {
    ChainScene scene;
    REQUIRE(scene.StartMachine());
    scene.AdvanceAndTrace(0.25);
    REQUIRE(scene.trace.machines.Size() == 1);
    CHECK(scene.trace.machines[0].machine == 0 && scene.trace.machines[0].stateIndex == 0);
    CHECK(scene.trace.transitions.IsEmpty() && scene.trace.steps.IsEmpty());
    CHECK(IsLastPath(scene.trace, 0, {}));

    scene.On(scene.toB);
    scene.AdvanceAndTrace(0.25);
    REQUIRE(scene.trace.machines.Size() == 1 && scene.trace.transitions.Size() == 1);
    const AnimationTracedTransition& transition = scene.trace.transitions[0];
    CHECK(transition.machine == 0 && transition.from == 0 && transition.to == 1);
    CHECK(transition.fromName == scene.N("A") && transition.toName == scene.N("B"));
    CHECK(transition.transition == 0);
    CHECK(transition.seconds == 0.25 && transition.duration == 1.0);
    CHECK(Near(transition.alpha, 0.25f, PlayTolerance));
    CHECK(TracedWeight(scene.trace, 1) == transition.alpha);
    CHECK(IsActivePath(scene.trace, 0, {0}) && IsLastPath(scene.trace, 0, {0}));
    CHECK(scene.trace.machines[0].stateIndex == 1);

    // 끝난 전이는 마지막 길로만 남는다.
    scene.AdvanceAndTrace(0.75);
    REQUIRE(scene.trace.machines.Size() == 1);
    CHECK(scene.trace.transitions.IsEmpty() && IsLastPath(scene.trace, 0, {0}));

    scene.graph->Reset();
    scene.Off(scene.toB);
    scene.AdvanceAndTrace(0.25);
    REQUIRE(scene.trace.machines.Size() == 1);
    CHECK(IsLastPath(scene.trace, 0, {}));
}

TEST(AnimationGraphTransitionTrace_OverlappingTransitions) {
    ChainScene scene;
    REQUIRE(scene.StartMachine());
    scene.AdvanceAndTrace(0.25);
    scene.On(scene.toB);
    scene.AdvanceAndTrace(0.25);
    scene.On(scene.toC);
    scene.AdvanceAndTrace(0.25);
    REQUIRE(scene.trace.transitions.Size() == 2);
    const AnimationTracedTransition& older = scene.trace.transitions[0];
    const AnimationTracedTransition& newer = scene.trace.transitions[1];
    CHECK(older.transition == 0 && older.seconds == 0.5 && Near(older.alpha, 0.5f, PlayTolerance));
    CHECK(newer.transition == 1 && newer.seconds == 0.25);
    CHECK(newer.from == 1 && newer.to == 2 && Near(newer.alpha, 0.25f, PlayTolerance));
    // 새 전이가 먼저 자기 몫을 떼고 나머지를 앞의 전이가 나눈다.
    const float rest = 1.0f - newer.alpha;
    CHECK(Near(TracedWeight(scene.trace, 0), rest * (1.0f - older.alpha), PlayTolerance));
    CHECK(Near(TracedWeight(scene.trace, 1), rest * older.alpha, PlayTolerance));
    CHECK(Near(TracedWeight(scene.trace, 2), newer.alpha, PlayTolerance));
    CHECK(IsActivePath(scene.trace, 0, {0}) && IsActivePath(scene.trace, 1, {1}));
    CHECK(IsLastPath(scene.trace, 0, {1}));
}

// 막힌 분기점을 거쳐 돌아온 뒤 분기점 둘을 지난다. 지나온 것만 남는다.
TEST(AnimationGraphTransitionTrace_ThroughJunctions) {
    MachineScene scene;
    const AnimationValueRef go = scene.Switch("Go");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 blocked = scene.machine.Junction("Blocked", scene.always);
    const uint32 first = scene.machine.Junction("First", scene.always);
    const uint32 second = scene.machine.Junction("Second", scene.always);
    const AnimationValueRef never = ConstantBool(scene.t, false);
    const uint32 toBlocked = scene.machine.Go(a, blocked, go);
    (void)scene.machine.Go(blocked, b, never);
    const uint32 toFirst = scene.machine.Go(a, first, go);
    const uint32 toSecond = scene.machine.Go(first, second, scene.always);
    const uint32 toB = scene.machine.Go(second, b, scene.always);
    REQUIRE(toBlocked == 0 && scene.StartMachine());
    REQUIRE(scene.Advance(0.25));
    scene.On(go);
    REQUIRE(scene.Advance(0.25));
    AnimationGraphTrace trace(scene.Memory());
    REQUIRE(scene.graph->CollectTrace(trace) && trace.transitions.Size() == 1);
    CHECK(trace.transitions[0].from == a && trace.transitions[0].to == b);
    CHECK(trace.transitions[0].transition == toB);
    CHECK(IsActivePath(trace, 0, {toFirst, toSecond, toB}));
    CHECK(IsLastPath(trace, 0, {toFirst, toSecond, toB}));
}

// 별칭에서 나가는 전이는 여러 상태가 함께 쓴다. 떠난 것은 실제로 있던 상태다.
TEST(AnimationGraphTransitionTrace_SharedByAnAlias) {
    MachineScene scene;
    const AnimationValueRef next = scene.Switch("Next");
    const AnimationValueRef stop = scene.Switch("Stop");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 end = scene.Hold("End", 16.0f);
    TransitionOptions atOnce;
    atOnce.seconds = 0.0f;
    const uint32 toEnd = scene.machine.Go(a, end, stop);
    (void)scene.machine.Go(a, b, next, atOnce);
    scene.machine.Share(b, toEnd);
    REQUIRE(scene.StartMachine());
    scene.On(next);
    REQUIRE(scene.Advance(0.25) && scene.IsIn("B"));
    scene.On(stop);
    REQUIRE(scene.Advance(0.25));
    AnimationGraphTrace trace(scene.Memory());
    REQUIRE(scene.graph->CollectTrace(trace) && trace.transitions.Size() == 1);
    CHECK(trace.transitions[0].from == b && trace.transitions[0].fromName == scene.N("B"));
    CHECK(trace.transitions[0].to == end && IsActivePath(trace, 0, {toEnd}));
}

// 상한을 넘어 오래된 것이 빠져도 남은 전이가 자기 길을 지킨다. 길의 길이가 번갈아 다르다.
TEST(AnimationGraphTransitionTrace_PathsFollowTheirTransitions) {
    constexpr uint32 Transitions = AnimationMaxActiveTransitions + 3;
    MachineScene scene;
    const AnimationValueRef go = scene.Switch("Go");
    // 상태와 분기점의 이름은 한 글자씩이다.
    constexpr StringView Names = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    uint32 used = 0;
    const auto nextName = [&]() noexcept { return StringView(Names.Data() + used++, 1); };
    uint32 states[Transitions + 1] = {};
    for (uint32& state : states) {
        state = scene.Hold(nextName(), 0.0f);
    }

    // 짝수 번째는 분기점을 거친다.
    uint32 before[Transitions] = {};
    uint32 last[Transitions] = {};
    for (uint32 index = 0; index < Transitions; ++index) {
        uint32 from = states[index];
        if (index % 2 == 0) {
            const uint32 junction = scene.machine.Junction(nextName(), scene.always);
            before[index] = scene.machine.Go(from, junction, go);
            from = junction;
        }

        last[index] = scene.machine.Go(from, states[index + 1], go);
    }

    MachineOptions options;
    options.maxTransitions = 1;
    REQUIRE(scene.StartMachine(0, options) && scene.Advance(0.03125));
    scene.On(go);
    AnimationGraphTrace trace(scene.Memory());
    for (uint32 taken = 1; taken <= Transitions; ++taken) {
        REQUIRE(scene.Advance(0.03125) && scene.graph->CollectTrace(trace));
        const uint32 active = math::Min(taken, AnimationMaxActiveTransitions);
        REQUIRE(trace.transitions.Size() == active);
        for (uint32 index = 0; index < active; ++index) {
            const uint32 which = taken - active + index;
            CHECK(trace.transitions[index].transition == last[which]);
            CHECK(which % 2 == 0 ? IsActivePath(trace, index, {before[which], last[which]})
                                 : IsActivePath(trace, index, {last[which]}));
        }
    }
}

// 섞는 시간이 없는 전이는 같은 갱신에서 끝난다. 탄 길은 남는다.
TEST(AnimationGraphTransitionTrace_InstantTransitions) {
    TransitionOptions atOnce;
    atOnce.seconds = 0.0f;
    TransitionOptions inertial;
    inertial.mode = AnimationTransitionMode::Inertial;
    for (const TransitionOptions& options : {atOnce, inertial}) {
        ChainScene scene(options);
        REQUIRE(scene.StartMachine());
        scene.AdvanceAndTrace(0.25);
        scene.On(scene.toB);
        scene.AdvanceAndTrace(0.25);
        REQUIRE(scene.trace.machines.Size() == 1);
        CHECK(scene.trace.transitions.IsEmpty());
        CHECK(IsLastPath(scene.trace, 0, {0}) && scene.trace.machines[0].stateIndex == 1);
    }
}

inline constexpr uint64 MaxTransitionTraceAttempts = 4096;

TEST(AnimationGraphTransitionTrace_FailsAtEveryAllocation) {
    ChainScene scene;
    REQUIRE(scene.StartMachine());
    scene.AdvanceAndTrace(0.25);
    scene.On(scene.toB);
    scene.AdvanceAndTrace(0.25);
    NFailAllocator failing(scene.Memory());
    uint64 failures = 0;
    bool collected = false;
    for (uint64 attempt = 1; attempt < MaxTransitionTraceAttempts && !collected; ++attempt) {
        AnimationGraphTrace trace(failing);
        failing.FailOnAttempt(attempt);
        const auto made = scene.graph->CollectTrace(trace);
        failing.DisableFailure();
        collected = made.IsOk();
        failures += collected ? 0 : 1;
        CHECK(collected || (made.Error() == ErrorCode::OutOfMemory && trace.graphs.IsEmpty() &&
                            trace.transitions.IsEmpty() && trace.steps.IsEmpty()));
        CHECK(!collected || trace.transitions.Size() == 1);
    }

    CHECK(collected && failures > 0);
}

// --- 값 ---

// 값이 없으면 음수다.
float TracedFloat(const AnimationGraphInstance& graph, AnimationValueRef value,
                  uint32 unit = 0) noexcept {
    const Optional<AnimationValueSlot> slot = graph.TracedValue(unit, value);
    return slot ? slot->AsFloat() : -1.0f;
}

TEST(AnimationGraphTracedValue_OnlyWhatTheLastUpdateComputed) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f) && scene.AddHold(5.0f));
    const AnimationValueRef amount = scene.Float("Amount", 0.5f);
    const AnimationValueRef half = scene.t.Constant(0.5f);
    const uint32 weight = scene.t.Command("Animation.Multiply.Float", {amount, half});
    const uint32 rate = scene.t.Command("Animation.Multiply.Float", {half, half});
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, TableBuilder::Result(weight), {weight});
    // 클립 0의 빠르기만 rate를 쓴다.
    (void)scene.t.Pose(AnimationClipNodeKey, {}, {TableBuilder::Result(rate), half}, {rate});
    scene.Properties<AnimationClipNodeProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("clip", ClipGuid(0)).IsOk();
    });
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    const AnimationGraphInstance& graph = *scene.graph;
    // 갱신하기 전에는 아무것도 없다.
    CHECK(!graph.TracedValue(0, amount) && !graph.TracedValue(0, TableBuilder::Result(weight)));

    REQUIRE(scene.Update(0.125));
    CHECK(TracedFloat(graph, amount) == 0.5f && TracedFloat(graph, half) == 0.5f);
    CHECK(TracedFloat(graph, TableBuilder::Result(weight)) == 0.25f);
    CHECK(TracedFloat(graph, TableBuilder::Result(rate)) == 0.25f);

    // 클립 0이 보이지 않으면 그 빠르기는 계산하지 않는다. 앞의 값을 보이지 않는다.
    scene.Set(amount, 2.0f);
    REQUIRE(scene.Update(0.125));
    CHECK(TracedFloat(graph, amount) == 2.0f);
    CHECK(TracedFloat(graph, TableBuilder::Result(weight)) == 1.0f);
    CHECK(!graph.TracedValue(0, TableBuilder::Result(rate)));

    // 없는 자리와 없는 그래프다.
    CHECK(!graph.TracedValue(0, TableBuilder::Result(rate + 1)));
    CHECK(!graph.TracedValue(0, AnimationValueRef::Make(AnimationValueTable::Parameter, 1)));
    CHECK(!graph.TracedValue(1, amount));
}

// 한 갱신에 두 번 계산한 조건은 마지막 값이다.
TEST(AnimationGraphTracedValue_ConditionsKeepTheLastResult) {
    MachineScene scene;
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    const uint32 seconds = scene.t.Command(AnimationStateSecondsNodeKey, {});
    scene.CommandProperties<AnimationStateSecondsProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteText("machine", "").IsOk(); });
    const uint32 waited = scene.t.Command("Animation.GreaterEqual.Float",
                                          {TableBuilder::Result(seconds), scene.t.Constant(0.5f)});
    const auto condition = [&]() noexcept {
        return MakeCondition(scene.t, TableBuilder::Result(waited), {seconds, waited});
    };
    (void)scene.machine.Go(a, b, condition());
    (void)scene.machine.Go(b, c, condition());
    REQUIRE(scene.StartMachine() && scene.Advance(0.25));
    const auto isTrue = [&]() noexcept {
        const auto value = scene.graph->TracedValue(0, TableBuilder::Result(waited));
        return value && value->AsBool();
    };
    CHECK(!isTrue() && TracedFloat(*scene.graph, TableBuilder::Result(seconds)) == 0.0f);
    REQUIRE(scene.Advance(0.25) && scene.Advance(0.25));
    // 참이어서 B로 갔고, B에서 다시 계산해 거짓이다.
    CHECK(scene.IsIn("B") && !isTrue());
    CHECK(TracedFloat(*scene.graph, TableBuilder::Result(seconds)) == 0.0f);
}

TEST(AnimationGraphTracedValue_InsideACalledGraph) {
    CallScene scene;
    REQUIRE(scene.AddHold(1.0f));
    const AnimationValueRef amount = scene.Float("Amount", 0.25f);
    const uint32 doubled = scene.t.Command("Animation.Add.Float", {amount, amount});
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, TableBuilder::Result(doubled), {doubled});
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(0);
    const uint32 inner = scene.TakeGraph();
    const AnimationValueRef given = scene.Float("Given", 0.125f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(inner, "Inner", {}, {{"Amount", AnimationValueType::Float, given}});
    REQUIRE(scene.Start() && scene.Update(0.125));
    CHECK(TracedFloat(*scene.graph, given) == 0.125f);
    CHECK(TracedFloat(*scene.graph, amount, 1) == 0.125f);
    CHECK(TracedFloat(*scene.graph, TableBuilder::Result(doubled), 1) == 0.25f);
    CHECK(!scene.graph->TracedValue(0, TableBuilder::Result(doubled)));
}

} // namespace animation_graph_transition_trace_tests
