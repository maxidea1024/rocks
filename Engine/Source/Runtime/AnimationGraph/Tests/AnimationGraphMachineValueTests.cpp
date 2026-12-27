#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.h>
#include <Base/InitializerList.h>

// 상태 값을 읽는 노드와 조건의 계산이다(Docs/Design/AnimationGraph 16.7절).
namespace animation_graph_machine_value_tests {

using namespace animation_graph_play_test;

// 명령이 모두 결과 하나를 내므로 결과의 번호가 명령의 번호다.
uint32 StateSeconds(MachineScene& scene, StringView machine) noexcept {
    const uint32 command = scene.t.Command(AnimationStateSecondsNodeKey, {});
    scene.CommandProperties<AnimationStateSecondsProperties>(
        [&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("machine", machine).IsOk();
        });
    return command;
}

uint32 StateValue(MachineScene& scene, StringView key, StringView machine,
                  StringView state) noexcept {
    const uint32 command = scene.t.Command(key, {});
    scene.CommandProperties<AnimationStateValueProperties>(
        [&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("machine", machine) && writer.WriteText("state", state);
        });
    return command;
}

// source 명령의 결과를 compare로 limit과 비교하는 조건이다.
AnimationProgramCondition Compare(MachineScene& scene, uint32 source, StringView compare,
                                  float limit) noexcept {
    const uint32 command =
        scene.t.Command(compare, {TableBuilder::Result(source), scene.t.Constant(limit)});
    return MakeCondition(scene.t, TableBuilder::Result(command), {source, command});
}

TransitionOptions NoBlend() noexcept {
    TransitionOptions options;
    options.seconds = 0.0f;
    return options;
}

// 조건에서 이름을 비우면 그 조건을 가진 상태 기계다. 조건은 전이를 볼 때마다 새로 계산한다.
TEST(AnimationGraphMachineValues_SecondsInACondition) {
    for (const StringView name : {StringView(""), MainMachine}) {
        MachineScene scene;
        const uint32 a = scene.Hold("A", 0.0f);
        const uint32 b = scene.Hold("B", 8.0f);
        const uint32 c = scene.Hold("C", 16.0f);
        const uint32 seconds = StateSeconds(scene, name);
        // 두 전이가 조건의 명령 목록을 함께 쓸 수는 없다.
        const auto waits = [&]() noexcept {
            return Compare(scene, seconds, "Animation.GreaterEqual.Float", 0.5f);
        };
        (void)scene.machine.Go(a, b, waits(), NoBlend());
        // B로 바뀐 순간 시간이 0이므로 같은 갱신에 이어 가지 않는다.
        (void)scene.machine.Go(b, c, waits(), NoBlend());
        REQUIRE(scene.StartMachine());
        CHECK(scene.Step(0.25) == 0.0f && scene.Step(0.25) == 0.0f);
        CHECK(scene.Step(0.25) == 8.0f && scene.ChangeCount() == 1);
        CHECK(scene.Step(0.25) == 8.0f);
        CHECK(scene.Step(0.25) == 16.0f);
    }
}

TEST(AnimationGraphMachineValues_RemainingTimeInACondition) {
    const auto leavesAfter = [](StringView key, float limit, float rate) noexcept {
        MachineScene scene;
        const uint32 a = scene.Slider("A", {}, false);
        const uint32 b = scene.Hold("B", 0.0f);
        const uint32 remaining = StateValue(scene, key, "", "");
        (void)scene.machine.Go(a, b, Compare(scene, remaining, "Animation.Less.Float", limit),
                               NoBlend());
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        const uint32 inputs[] = {2, 3};
        (void)scene.machine.Add(a, inputs);
        (void)scene.PlayClip(0, scene.t.Constant(rate), scene.t.Constant(0.0f),
                             scene.stateClips[0].options);
        (void)scene.PlayClip(1);
        CHECK(scene.Start());
        constexpr uint32 Limit = 32;
        uint32 updates = 0;
        while (updates < Limit && !scene.IsIn("B")) {
            (void)scene.Step(0.125);
            ++updates;
        }

        return updates;
    };
    // 1초 클립이다. 0.625초가 지나면 0.375초가 남고, 다음 갱신에서 본다.
    CHECK(leavesAfter(AnimationStateRemainingSecondsNodeKey, 0.4f, 1.0f) == 6);
    CHECK(leavesAfter(AnimationStateRemainingFractionNodeKey, 0.4f, 1.0f) == 6);
    // 두 배로 재생하면 남은 시간은 반이고 비율은 그대로다.
    CHECK(leavesAfter(AnimationStateRemainingSecondsNodeKey, 0.4f, 2.0f) == 2);
    CHECK(leavesAfter(AnimationStateRemainingFractionNodeKey, 0.4f, 2.0f) == 4);
    // 끝나지 않는 재생의 남은 시간은 아주 크다. 0으로 바뀌지 않는다.
    CHECK(leavesAfter(AnimationStateRemainingSecondsNodeKey, 0.4f, 0.0f) == 32);
    CHECK(leavesAfter(AnimationStateRemainingFractionNodeKey, 0.4f, 0.0f) == 32);
}

TEST(AnimationGraphMachineValues_WeightInACondition) {
    MachineScene scene;
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 0.0f);
    const uint32 weight = StateValue(scene, AnimationStateWeightNodeKey, "", "B");
    (void)scene.machine.Go(a, b, scene.always);
    (void)scene.machine.Go(b, c, Compare(scene, weight, "Animation.GreaterEqual.Float", 0.5f),
                           NoBlend());
    MachineOptions options;
    options.skipFirstTransition = false;
    REQUIRE(scene.StartMachine(0, options));
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    CHECK(Near(scene.Step(0.25), 4.0f, PlayTolerance) && scene.IsIn("B"));
    CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("C"));
}

// pose 입력에서 읽으면 뒤에 있는 상태 기계는 앞 갱신의 값이다.
TEST(AnimationGraphMachineValues_PoseInputsReadThePreviousUpdate) {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    (void)scene.machine.Go(a, b, toB);
    REQUIRE(scene.AddHold(32.0f));
    const uint32 weight = StateValue(scene, AnimationStateWeightNodeKey, MainMachine, "B");
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 5, TableBuilder::Result(weight), {weight});
    (void)scene.AddMachine();
    (void)scene.PlayClip(2);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.On(toB);
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    // 상태 기계는 4이고 가중은 앞 갱신의 0.25다.
    CHECK(Near(scene.Step(0.25), 11.0f, PlayTolerance));
}

// 다시 들어간 상태의 재생이 아직 진행하지 않았으면, 뒤에 있는 상태 기계도 지난번의 끝을 보지
// 않는다.
TEST(AnimationGraphMachineValues_ReenteredStateHasNoOldEnd) {
    MachineScene scene;
    const AnimationValueRef away = scene.Switch("Away");
    const AnimationValueRef back = scene.Switch("Back");
    const uint32 a = scene.Slider("A", {}, false);
    const uint32 b = scene.Hold("B", 0.0f);
    (void)scene.machine.Go(a, b, away, NoBlend());
    (void)scene.machine.Go(b, a, back, NoBlend());
    REQUIRE(scene.AddHold(0.0f));
    // A의 끝이 보이는 동안 Seen에 머무는 기계다.
    MachineBuilder watcher(scene.t);
    const uint32 waiting = watcher.State("Waiting");
    const uint32 seen = watcher.State("Seen");
    const uint32 remaining =
        StateValue(scene, AnimationStateRemainingSecondsNodeKey, MainMachine, "A");
    (void)watcher.Go(waiting, seen, Compare(scene, remaining, "Animation.Less.Float", 0.1f),
                     NoBlend());
    (void)watcher.Go(seen, waiting, Compare(scene, remaining, "Animation.GreaterEqual.Float", 0.1f),
                     NoBlend());
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 5, scene.t.Constant(0.5f));
    (void)scene.AddMachine();
    MachineOptions options;
    options.name = "Watcher";
    const uint32 inputs[] = {6, 7};
    (void)watcher.Add(waiting, inputs, options);
    (void)scene.PlayClip(2);
    (void)scene.PlayClip(2);
    REQUIRE(scene.Start());
    // 첫 갱신의 재생은 상태 기계가 모두 갱신된 뒤에 진행한다.
    (void)scene.Step(1.0);
    CHECK(scene.IsIn("Waiting", "Watcher"));
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("Seen", "Watcher"));
    scene.On(away);
    (void)scene.Step(0.25);
    scene.Off(away);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("B") && scene.IsIn("Waiting", "Watcher"));
    scene.On(back);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("A") && scene.IsIn("Waiting", "Watcher"));
    scene.Off(back);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("Waiting", "Watcher"));
}

// 없는 상태 기계나 상태는 0이다. pose 입력에서는 이름이 비어도 가리키는 것이 없다.
TEST(AnimationGraphMachineValues_UnknownNames) {
    struct Case {
        StringView key;
        StringView machine;
        StringView state;
        float expected;
    };
    const Case cases[] = {
        {AnimationStateWeightNodeKey, "Other", "A", 0.0f},
        {AnimationStateWeightNodeKey, MainMachine, "Other", 0.0f},
        {AnimationStateWeightNodeKey, "", "A", 0.0f},
        {AnimationStateWeightNodeKey, MainMachine, "A", 1.0f},
        {AnimationStateWeightNodeKey, MainMachine, "", 1.0f},
        {AnimationStateRemainingFractionNodeKey, "Other", "", 1.0f},
        {AnimationStateRemainingFractionNodeKey, MainMachine, "Other", 1.0f},
        // 앞 갱신이 끝났을 때 1초 클립의 0.25초였다.
        {AnimationStateRemainingFractionNodeKey, MainMachine, "A", 0.75f},
    };
    for (const Case& entry : cases) {
        MachineScene scene;
        const uint32 a = scene.Slider("A");
        const uint32 value = StateValue(scene, entry.key, entry.machine, entry.state);
        REQUIRE(scene.AddHold(0.0f) && scene.AddHold(1.0f));
        // 상태 기계와 value의 반씩이다.
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
        const uint32 inputs[] = {4};
        (void)scene.machine.Add(a, inputs);
        (void)scene.Blend(5, 6, TableBuilder::Result(value), {value});
        (void)scene.PlayClip(0);
        (void)scene.PlayClip(1);
        (void)scene.PlayClip(2);
        REQUIRE(scene.Start());
        (void)scene.Step(0.25);
        CHECK(Near(2.0f * scene.Step(0.0) - 2.0f, entry.expected, PlayTolerance));
        CHECK(!scene.graph->TakeInvalidValue());
    }
}

} // namespace animation_graph_machine_value_tests
