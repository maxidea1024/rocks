#include "AnimationGraphCallTestScene.h"
#include "AnimationGraphRandomPlayTestScene.h"

// 불린 그래프와 전이 그래프, 무작위 재생이 만나는 곳이다(Docs/Design/AnimationGraph 19.2, 19.6,
// 19.7절).
namespace animation_graph_call_state_tests {

using namespace animation_graph_play_test;

// 전이가 겹치면 전이 그래프 안의 부르는 노드를 한 프레임에 두 번 평가한다. 값은 같은 내용을 펴 놓은
// AnimationGraphMachineTransition_RepeatedReadsTheSavedPoseAgain과 같다.
TEST(AnimationGraphCallState_ATransitionGraphEvaluatesTheCallTwice) {
    CallScene scene;
    REQUIRE(scene.AddHold(16.0f));
    // 입력과 저장한 pose를 반씩 섞는다.
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.InputPose("From");
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    const uint32 mix = scene.TakeGraph();

    const AnimationValueRef toB = scene.Switch("ToB");
    const AnimationValueRef toA = scene.Switch("ToA");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 there = scene.machine.Go(a, b, toB, WithGraph());
    (void)scene.machine.Go(b, a, toA);
    scene.AddStates();
    // 출력, 상태 기계, 두 상태 뒤다.
    constexpr uint32 Graph = 4;
    CHECK(scene.CallGraph(mix, "Mix", {{"From", Graph + 1}}) == Graph);
    (void)scene.t.Pose(AnimationTransitionSourceNodeKey, {});
    scene.machine.SetGraph(there, Graph);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.On(toB);
    CHECK(Near(scene.Step(0.125), 8.0f, PlayTolerance));
    scene.Off(toB);
    scene.On(toA);
    CHECK(Near(scene.Step(0.03125), 6.0f, PlayTolerance));
    scene.On(toB);
    scene.Off(toA);
    CHECK(Near(scene.Step(0.0625), 9.0f, PlayTolerance));
    // 다시 평가해도 같다.
    CHECK(scene.Evaluate() && scene.BuffersAreFree() && Near(scene.X(), 9.0f, PlayTolerance));
}

// 바깥의 자동 전이는 불린 그래프의 전이 그래프가 재생하는 클립을 보지 않는다. 시각은 펴 놓은
// AnimationGraphMachineTransition_GraphPlaybackIsNotTheState와 같다.
TEST(AnimationGraphCallState_InnerTransitionGraphsDoNotCount) {
    CallScene scene;
    const AnimationValueRef inner = scene.Switch("ToB");
    const uint32 a = scene.Slider("A", {}, false);
    const uint32 b = scene.Slider("B", {}, false);
    const uint32 go = scene.machine.Go(a, b, inner, WithGraph(2.0f));
    REQUIRE(scene.AddHold(0.0f));
    const uint32 held = scene.LastClip();
    scene.AddStates();
    // 4: 두 상태를 섞은 것과 클립의 반반이다.
    (void)scene.Blend(5, 8, scene.t.Constant(0.5f));
    (void)scene.AddCrossfade(scene.t.Command(AnimationTransitionAlphaNodeKey, {}));
    PlayOptions once;
    once.loop = false;
    (void)scene.PlayClip(held, once);
    scene.machine.SetGraph(go, 4);
    const uint32 graph = scene.TakeGraph();

    const AnimationValueRef toB = scene.Switch("ToB");
    const uint32 inside = scene.machine.State("Inside");
    const uint32 after = scene.machine.State("After");
    TransitionOptions leaves;
    leaves.seconds = 0.0f;
    leaves.triggerTime = 0.3125f;
    (void)scene.machine.GoAtEnd(inside, after, leaves);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const uint32 inputs[] = {2, 3};
    (void)scene.machine.Add(inside, inputs);
    (void)scene.CallGraph(graph, "Call", {}, {{"ToB", AnimationValueType::Bool, toB}});
    (void)scene.PlayClip(held);
    REQUIRE(scene.Start());
    (void)scene.Step(0.5);
    scene.On(toB);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("Inside") && scene.IsIn("B", "Call/Main"));
    (void)scene.Step(0.0625);
    CHECK(scene.IsIn("After"));
}

// 같은 그래프를 두 번 불러도 무작위 재생의 순서가 다르다.
TEST(AnimationGraphCallState_CallsHaveTheirOwnRandomOrder) {
    // 어느 둘의 가운데도 이 가운데 하나가 아니다.
    constexpr float Places[] = {0.0f, 8.0f, 24.0f, 56.0f};
    constexpr uint32 Plays = 16;
    CallScene scene;
    RandomEntry entries[4];
    for (uint32 clip = 0; clip < 4; ++clip) {
        REQUIRE(scene.AddHold(Places[clip]));
        entries[clip].clip = clip;
    }

    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)PlayRandom(scene, entries);
    const uint32 graph = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.CallGraph(graph, "Left");
    (void)scene.CallGraph(graph, "Right");
    REQUIRE(scene.Start());
    uint32 different = 0;
    for (uint32 play = 0; play < Plays; ++play) {
        (void)scene.Slide(0.5);
        const float x = scene.Slide(0.5);
        bool same = false;
        for (const float place : Places) {
            same = same || Near(x, place, PlayTolerance);
        }

        different += same ? 0 : 1;
    }

    CHECK(different > 0);
}

} // namespace animation_graph_call_state_tests
