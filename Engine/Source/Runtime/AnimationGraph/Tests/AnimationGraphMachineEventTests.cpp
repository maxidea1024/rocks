#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.h>

// 상태 기계의 알림과 관성이다(Docs/Design/AnimationGraph 6.7절, 16.9·16.10절).
namespace animation_graph_machine_event_tests {

using namespace animation_graph_play_test;

// --- 알림 ---

// A → B → C이고 상태와 전이마다 알림이 모두 있다. B의 클립은 0.125초에 이벤트가 있다.
struct EventScene : MachineScene {
    explicit EventScene(float seconds = 1.0f) noexcept {
        toB = Switch("ToB");
        toC = Switch("ToC");
        const uint32 a = Hold("A", 0.0f, {false, "AIn", "AOut", "AFull", "AGone"});
        const uint32 b = Hold("B", 8.0f, {false, "BIn", "BOut", "BFull", "BGone"});
        const uint32 c = Hold("C", 16.0f, {false, "CIn", "COut", "CFull", "CGone"});
        CHECK(clips.AddEvent(1, 0.125f));
        TransitionOptions there;
        there.seconds = seconds;
        there.started = "ABStart";
        there.ended = "ABEnd";
        there.interrupted = "ABStop";
        TransitionOptions next = there;
        next.started = "BCStart";
        next.ended = "BCEnd";
        next.interrupted = "BCStop";
        (void)machine.Go(a, b, toB, there);
        (void)machine.Go(b, c, toC, next);
    }

    AnimationValueRef toB;
    AnimationValueRef toC;
};

TEST(AnimationGraphMachineEvents_OrderOfOneTransition) {
    EventScene scene;
    REQUIRE(scene.StartMachine());
    CHECK(scene.StepEvents(0.25, {"AIn"}));
    scene.On(scene.toB);
    // 상태 기계의 알림이 클립의 이벤트보다 앞이다.
    CHECK(scene.StepEvents(0.25, {"AOut", "BIn", "ABStart", ""}));
    CHECK(scene.StepEvents(0.5, {}));
    CHECK(scene.StepEvents(0.25, {"AGone", "ABEnd", "BFull"}));
    CHECK(scene.StepEvents(0.0625, {}));
}

// 새 전이는 진행 중인 가장 새 전이의 중단을 먼저 알린다. 끝나면 가려진 상태가 모두 사라진다.
TEST(AnimationGraphMachineEvents_InterruptedTransition) {
    EventScene scene;
    REQUIRE(scene.StartMachine());
    CHECK(scene.StepEvents(0.25, {"AIn"}));
    scene.On(scene.toB);
    CHECK(scene.StepEvents(0.0625, {"AOut", "BIn", "ABStart"}));
    scene.On(scene.toC);
    CHECK(scene.StepEvents(0.03125, {"ABStop", "BOut", "CIn", "BCStart"}));
    // 앞 전이가 먼저 끝나면 그 출발 상태만 사라지고, 전이의 끝은 알리지 않는다.
    CHECK(scene.StepEvents(0.015625, {}));
    CHECK(scene.StepEvents(0.890625, {"AGone", ""}));
    CHECK(scene.StepEvents(0.0625, {"BGone", "BCEnd", "CFull"}));
}

// 보인 적이 없는 상태는 사라졌다고 알리지 않는다.
TEST(AnimationGraphMachineEvents_PassedStatesNeverFade) {
    EventScene scene(0.0f);
    REQUIRE(scene.StartMachine());
    CHECK(scene.StepEvents(0.25, {"AIn"}));
    scene.On(scene.toB);
    scene.On(scene.toC);
    CHECK(scene.StepEvents(0.25, {"AOut", "BIn", "ABStart", "ABStop", "BOut", "CIn", "BCStart",
                                  "AGone", "BCEnd", "CFull"}));
}

// 첫 갱신에서 건너뛴 전이는 상태의 알림만 낸다.
TEST(AnimationGraphMachineEvents_SkippedFirstTransitions) {
    EventScene scene;
    REQUIRE(scene.StartMachine());
    scene.On(scene.toB);
    CHECK(scene.StepEvents(0.0625, {"AIn", "AOut", "BIn"}));
    CHECK(scene.StepEvents(0.03125, {}));

    EventScene blending;
    MachineOptions options;
    options.skipFirstTransition = false;
    REQUIRE(blending.StartMachine(0, options));
    blending.On(blending.toB);
    CHECK(blending.StepEvents(0.0625, {"AIn", "AOut", "BIn", "ABStart"}));
}

// 이벤트를 모으지 않는 갱신은 알림을 버리지만 상태가 바뀐 기록은 남긴다.
TEST(AnimationGraphMachineEvents_UpdatesWithoutEvents) {
    EventScene scene;
    REQUIRE(scene.StartMachine());
    (void)scene.Step(0.25);
    CHECK(scene.graph->Events().IsEmpty() && scene.Changed(0, "", "A"));
    scene.On(scene.toB);
    (void)scene.Step(0.25);
    CHECK(scene.graph->Events().IsEmpty() && scene.Changed(0, "A", "B"));
    CHECK(scene.StepEvents(0.0625, {}) && scene.ChangeCount() == 0);
    CHECK(scene.StepEvents(0.6875, {"AGone", "ABEnd", "BFull"}));
}

// 쓰이지 않다가 다시 쓰이면 첫 상태의 시작만 알린다. 있던 상태가 끝났다고는 알리지 않는다.
TEST(AnimationGraphMachineEvents_RelevantAgain) {
    MachineScene scene;
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    const AnimationValueRef toB = scene.Switch("ToB");
    const uint32 a = scene.Hold("A", 0.0f, {false, "AIn", "AOut", "AFull", "AGone"});
    const uint32 b = scene.Hold("B", 8.0f, {false, "BIn", "BOut", "BFull", "BGone"});
    TransitionOptions atOnce;
    atOnce.seconds = 0.0f;
    (void)scene.machine.Go(a, b, toB, atOnce);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    (void)scene.AddMachine();
    REQUIRE(scene.Start());
    CHECK(scene.StepEvents(0.25, {"AIn"}));
    scene.On(toB);
    CHECK(scene.StepEvents(0.25, {"AOut", "BIn", "AGone", "BFull"}));
    scene.Off(toB);
    scene.Set(weight, 0.0f);
    CHECK(scene.StepEvents(0.25, {}));
    scene.Set(weight, 1.0f);
    CHECK(scene.StepEvents(0.25, {"AIn"}));
}

// --- 떠나는 상태의 재생 ---

// 1초에 root가 10만큼 가는 A에서 20만큼 가는 B로 1초 동안 섞는다. 둘 다 이벤트가 있다.
struct LeavingScene : MachineScene {
    LeavingScene() noexcept {
        toB = Switch("ToB");
        CHECK(clips.AddMover(1, 1, 10.0f) && clips.AddEvent(0, 0.375f));
        const uint32 a = Play("A", 0);
        CHECK(clips.AddMover(1, 1, 20.0f) && clips.AddEvent(1, 0.125f));
        const uint32 b = Play("B", 1);
        (void)machine.Go(a, b, toB);
        started = StartMachine();
        CHECK(started);
    }

    AnimationValueRef toB;
    bool started = false;
};

// 떠나는 상태의 이벤트에는 그 표시가 있다.
TEST(AnimationGraphMachineEvents_LeavingStateIsInactive) {
    LeavingScene scene;
    REQUIRE(scene.started && scene.UpdateEvents(0.25) == 0);
    scene.On(scene.toB);
    REQUIRE(scene.UpdateEvents(0.25) == 2);
    for (const QueuedClipEvent& event : scene.graph->Events()) {
        CHECK(event.fromInactive == (event.source == scene.data->clips[0].data.Get()));
    }
}

// root motion도 상태의 가중대로 섞는다.
TEST(AnimationGraphMachineMotion_BlendsTheStates) {
    LeavingScene scene;
    REQUIRE(scene.started);
    const Optional<Transform3f> alone = scene.UpdateRootMotion(0.25);
    CHECK(alone && Near(alone->translation.x, 2.5f, 1.0e-3f));
    scene.On(scene.toB);
    // A는 2.5를 0.75만큼, B는 5를 0.25만큼 낸다.
    const Optional<Transform3f> blended = scene.UpdateRootMotion(0.25);
    CHECK(blended && Near(blended->translation.x, 3.125f, 1.0e-3f));
}

// --- 관성 ---

// A(x = 1)에서 B(x = 0)로 가는 기계다.
struct InertialScene : MachineScene {
    explicit InertialScene(const TransitionOptions& options,
                           const StateOptions& target = {}) noexcept {
        toB = Switch("ToB");
        a = Hold("A", 1.0f);
        b = Hold("B", 0.0f, target);
        (void)machine.Go(a, b, toB, options);
    }

    // 출력 <- 관성 <- 상태 기계다.
    bool StartWithNode() noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationInertializeNodeKey, {2});
        Properties<AnimationInertializeNodeProperties>(
            [](NodePropertyWriter&) noexcept { return true; });
        (void)AddMachine();
        return Start();
    }

    AnimationValueRef toB;
    uint32 a = 0;
    uint32 b = 0;
};

TransitionOptions Inertial(float seconds) noexcept {
    TransitionOptions options;
    options.seconds = seconds;
    options.mode = AnimationTransitionMode::Inertial;
    return options;
}

// 전이는 바로 끝나고 관성 노드가 차이를 줄인다.
TEST(AnimationGraphMachineInertia_NodeTakesTheRequest) {
    InertialScene scene(Inertial(1.0f));
    REQUIRE(scene.StartWithNode());
    CHECK(scene.Step(0.25) == 1.0f && scene.Step(0.25) == 1.0f);
    scene.On(scene.toB);
    // 멈춰 있던 크기 1이 1초에 줄 때의 값이다.
    CHECK(Near(scene.Step(0.25), 0.896484375f, PlayTolerance));
    CHECK(scene.Weight("A") == 0.0f && scene.Weight("B") == 1.0f);
    CHECK(Near(scene.Step(0.25), 0.5f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

TEST(AnimationGraphMachineInertia_ComponentTakesTheRequest) {
    InertialScene scene(Inertial(0.75f));
    REQUIRE(scene.StartMachine());
    CHECK(scene.data->program->UsesComponentInertia());
    CHECK(scene.Step(0.25) == 1.0f && scene.graph->InertialRequests().IsEmpty());
    scene.On(scene.toB);
    CHECK(scene.Step(0.25) == 0.0f);
    const Span<const AnimationInertialRequest> requests = scene.graph->InertialRequests();
    CHECK(requests.Size() == 1 && requests[0].seconds == 0.75f);
}

// 섞지 않고 건너뛴 전이는 관성도 부탁하지 않는다.
TEST(AnimationGraphMachineInertia_SkippedFirstTransition) {
    InertialScene scene(Inertial(1.0f));
    REQUIRE(scene.StartMachine());
    scene.On(scene.toB);
    CHECK(scene.Step(0.25) == 0.0f && scene.graph->InertialRequests().IsEmpty());
}

// 자동 전이가 늦었어도 관성의 시간은 줄이지 않는다.
TEST(AnimationGraphMachineInertia_LateAutomaticKeepsTheTime) {
    MachineScene scene;
    const uint32 a = scene.Slider("A", {}, false);
    const uint32 b = scene.Hold("B", 0.0f);
    (void)scene.machine.GoAtEnd(a, b, Inertial(0.5f));
    REQUIRE(scene.StartMachine());
    (void)scene.Step(0.875);
    (void)scene.Step(0.0625);
    const Span<const AnimationInertialRequest> requests = scene.graph->InertialRequests();
    CHECK(scene.IsIn("B") && requests.Size() == 1 && requests[0].seconds == 0.5f);
}

// 보이던 상태를 처음부터 다시 재생하는 전이는 튀는 자세를 관성으로 잇는다.
TEST(AnimationGraphMachineInertia_RestartedStates) {
    struct Case {
        bool allowSelf;
        bool alwaysReset;
        bool asks;
    };
    for (const Case& entry :
         {Case{true, true, true}, Case{true, false, false}, Case{false, true, false}}) {
        TransitionOptions options;
        options.allowSelf = entry.allowSelf;
        StateOptions target;
        target.alwaysReset = entry.alwaysReset;
        InertialScene scene(options, target);
        const AnimationValueRef back = scene.Switch("Back");
        (void)scene.machine.Go(scene.b, scene.a, back);
        REQUIRE(scene.StartMachine());
        CHECK(scene.data->program->UsesComponentInertia() == entry.asks);
        (void)scene.Step(0.25);
        scene.On(scene.toB);
        // B는 보이지 않았으므로 처음에는 부탁하지 않는다.
        (void)scene.Step(0.25);
        CHECK(scene.graph->InertialRequests().IsEmpty());
        scene.Off(scene.toB);
        scene.On(back);
        (void)scene.Step(0.125);
        CHECK(scene.Weight("B") > 0.0f && scene.graph->InertialRequests().IsEmpty());
        scene.Off(back);
        scene.On(scene.toB);
        (void)scene.Step(0.0625);
        const Span<const AnimationInertialRequest> requests = scene.graph->InertialRequests();
        CHECK(requests.Size() == (entry.asks ? 1u : 0u));
        CHECK(requests.IsEmpty() || requests[0].seconds == 1.0f);
    }
}

} // namespace animation_graph_machine_event_tests
