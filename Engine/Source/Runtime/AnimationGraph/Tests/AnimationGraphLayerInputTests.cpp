#include "AnimationGraphLayerTestScene.h"

#include <Base/InitializerList.h>

// 레이어를 바꿀 때 바깥의 입력이 이어지는지, 부르는 노드를 되돌리는 것과 겹칠 때와 남은 시간이다
// (Docs/Design/AnimationGraph 19.6, 19.8절). 시간은 모두 이진 소수다.
namespace animation_graph_layer_input_tests {

using namespace animation_graph_play_test;

// 바깥의 입력은 다시 시작하지 않는다.
TEST(AnimationGraphLayer_InputsContinue) {
    LayerScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const uint32 pass = scene.TakePassGraph();
    const uint32 other = scene.TakePassGraph();
    scene.AddOutput();
    (void)scene.Layer(pass, Upper, {{"Base", 2}});
    PlayOptions restarts;
    restarts.resetOnRelevant = true;
    (void)scene.PlayClip(0, restarts);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    REQUIRE(scene.SetLayer(Upper, other));
    CHECK(Near(scene.Slide(0.125), 3.0f, PlayTolerance) && scene.Runs(Upper, other));
}

// 상태에 다시 들어가며 온 되돌리라는 부탁이 옛 레이어에서 멈춰 있었다.
TEST(AnimationGraphLayer_WaitingResetsReachTheInputs) {
    LayerScene scene;
    REQUIRE(scene.AddHold(1.0f) && scene.AddSlide(0.0f, 8.0f));
    const AnimationValueRef shown = scene.Amount("Shown", 0.0f);
    scene.AddOutput();
    (void)scene.Blend(2, 3, shown);
    (void)scene.PlayClip(0);
    (void)scene.InputPose("Base");
    const uint32 mix = scene.TakeGraph();
    const uint32 pass = scene.TakePassGraph();

    const AnimationValueRef enter = scene.Switch("Enter");
    const AnimationValueRef leave = scene.Switch("Leave");
    const uint32 out = scene.machine.State("Out");
    const uint32 in = scene.machine.State("In");
    TransitionOptions cut;
    cut.seconds = 0.0f;
    (void)scene.machine.Go(out, in, enter, cut);
    (void)scene.machine.Go(in, out, leave, cut);
    scene.AddOutput();
    const uint32 inputs[] = {2, 3};
    (void)scene.machine.Add(out, inputs);
    (void)scene.PlayClip(0);
    (void)scene.Layer(mix, Upper, {{"Base", 4}});
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());

    REQUIRE(scene.SetFloat("Upper/Shown", 1.0f) == ErrorCode::None);
    scene.On(enter);
    REQUIRE(scene.Advance(0.125) && scene.Advance(0.25) && scene.IsIn("In"));
    scene.Off(enter);
    scene.On(leave);
    REQUIRE(scene.Advance(0.125) && scene.IsIn("Out"));
    // 다시 들어갈 때 옛 레이어는 입력을 읽지 않는다.
    REQUIRE(scene.SetFloat("Upper/Shown", 0.0f) == ErrorCode::None);
    scene.Off(leave);
    scene.On(enter);
    REQUIRE(scene.Advance(0.125) && scene.IsIn("In"));
    REQUIRE(scene.SetLayer(Upper, pass));
    CHECK(Near(scene.Step(0.125), 1.0f, PlayTolerance));
}

// 막 끼운 레이어는 처음 상태에 들어가며 안쪽을 되돌린다. 바깥의 입력까지 되돌리지는 않는다.
TEST(AnimationGraphLayer_InputsContinueThroughAFirstState) {
    LayerScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const uint32 pass = scene.TakePassGraph();
    const uint32 states = scene.TakeStatePassGraph();
    scene.AddOutput();
    (void)scene.Layer(pass, Upper, {{"Base", 2}});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    REQUIRE(scene.SetLayer(Upper, states));
    CHECK(Near(scene.Slide(0.125), 3.0f, PlayTolerance) && scene.Runs(Upper, states));
    // 상태 기계가 든 레이어끼리 바꿔도 같다.
    REQUIRE(scene.SetLayer(Upper, pass));
    CHECK(Near(scene.Slide(0.125), 4.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance));
}

// 상태 A의 자세는 레이어이고, 스위치를 켜면 A가 자기 자신으로 다시 들어가며 레이어를 되돌린다.
TEST(AnimationGraphLayer_ResetCallersDoNotBlend) {
    constexpr float LayerSeconds = 0.25f;
    for (const bool resets : {false, true}) {
        LayerScene scene;
        REQUIRE(scene.AddSlide(0.0f, 8.0f));
        const uint32 pass = scene.TakePassGraph();
        const uint32 states = scene.TakeStatePassGraph();
        const AnimationValueRef again = scene.Switch("Again");
        StateOptions state;
        state.alwaysReset = true;
        const uint32 a = scene.machine.State("A", state);
        TransitionOptions self;
        self.allowSelf = true;
        (void)scene.machine.Go(a, a, again, self);
        MachineOptions once;
        once.maxTransitions = 1;
        scene.AddOutput();
        const uint32 inputs[] = {2};
        (void)scene.machine.Add(a, inputs, once);
        (void)scene.Layer(pass, Upper, {{"Base", 3}}, {}, {LayerSeconds, {}});
        (void)scene.PlayClip(0);
        REQUIRE(scene.Start());
        CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
        REQUIRE(scene.SetLayer(Upper, states));
        if (resets) {
            scene.On(again);
        }

        // 되돌리면 입력도 처음부터 재생하고, 레이어는 앞의 자세와 잇지 않는다. 그때 남는 부탁은
        // 보이는 상태로 다시 들어간 상태 기계의 것이다. 둘 다 부탁하면 짧은 레이어의 시간이 남는다.
        CHECK(Near(scene.Step(0.25), resets ? 2.0f : 4.0f, PlayTolerance));
        REQUIRE(scene.graph->InertialRequests().Size() == 1);
        CHECK(scene.graph->InertialRequests()[0].seconds == (resets ? self.seconds : LayerSeconds));
    }
}

// 물러난 레이어의 남은 시간으로 자동 전이가 일어나지 않는다. isNested면 레이어 안의 레이어를
// 바꾼다.
void CheckTheOldRemainingTime(bool changes, bool isNested) noexcept {
    LayerScene scene;
    PlayOptions once;
    once.loop = false;
    const uint32 swing = scene.TakeSlider(once);
    const uint32 block = scene.TakeSlider(once);
    uint32 shown = swing;
    if (isNested) {
        scene.AddOutput();
        (void)scene.Layer(swing, "In");
        shown = scene.TakeGraph();
    }

    REQUIRE(scene.AddHold(0.0f));
    const uint32 hold = scene.LastClip();
    const uint32 play = scene.machine.State("Play");
    const uint32 done = scene.machine.State("Done");
    TransitionOptions atEnd;
    atEnd.triggerTime = 0.375f;
    (void)scene.machine.GoAtEnd(play, done, atEnd);
    scene.AddOutput();
    const uint32 inputs[] = {2, 3};
    (void)scene.machine.Add(play, inputs);
    (void)scene.Layer(shown, Upper);
    (void)scene.PlayClip(hold);
    REQUIRE(scene.Start() && scene.Advance(0.5) && scene.Advance(0.25) && scene.IsIn("Play"));
    REQUIRE(!changes || scene.SetLayer(isNested ? StringView("Upper/In") : Upper, block));
    REQUIRE(scene.Advance(0.125));
    CHECK(scene.IsIn(changes ? "Play" : "Done"));
}

TEST(AnimationGraphLayer_TheOldRemainingTimeIsForgotten) {
    for (const bool isNested : {false, true}) {
        CheckTheOldRemainingTime(false, isNested);
        CheckTheOldRemainingTime(true, isNested);
    }
}

} // namespace animation_graph_layer_input_tests
