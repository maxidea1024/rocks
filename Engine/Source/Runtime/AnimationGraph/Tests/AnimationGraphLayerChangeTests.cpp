#include "AnimationGraphLayerTestScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <Base/InitializerList.h>

// 레이어를 바꾸는 때, 거부하는 까닭, 기다리는 동안의 일이다(Docs/Design/AnimationGraph 19.8절).
// 시간은 모두 이진 소수다.
namespace animation_graph_layer_change_tests {

using namespace animation_graph_play_test;

// --- 바뀌는 때 ---

TEST(AnimationGraphLayer_ChangesAtTheNextUpdate) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(idle));
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    const AnimationGraphBinding* const old = scene.graph->FindGraph(scene.N(Upper));
    REQUIRE(scene.SetLayer(Upper, rifle));
    // 다음 갱신까지는 옛 레이어가 보인다.
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.X(), 1.0f, PlayTolerance) && scene.Runs(Upper, idle));
    CHECK(scene.graph->RetiredLayers().IsEmpty());
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance) && scene.Runs(Upper, rifle));
    REQUIRE(scene.graph->RetiredLayers().Size() == 1);
    CHECK(scene.graph->RetiredLayers()[0].Get() == old);
    scene.graph->ReleaseRetiredLayers();
    CHECK(scene.graph->RetiredLayers().IsEmpty());

    REQUIRE(scene.ResetLayer(Upper));
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance) && scene.Runs(Upper, idle));
    CHECK(scene.BuffersAreFree());
}

TEST(AnimationGraphLayer_ChangesAtOnceBeforeTheFirstUpdate) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(idle, {0.25f, {}}) && scene.SetLayer(Upper, rifle));
    // 낸 이벤트가 없으므로 쥐고 있을 것도 없다.
    CHECK(scene.Runs(Upper, rifle) && scene.graph->RetiredLayers().IsEmpty());
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());

    // 되돌린 뒤에도 보이는 것이 없다. 앞에 낸 이벤트의 구간은 남아 있을 수 있다.
    scene.graph->Reset();
    REQUIRE(scene.SetLayer(Upper, idle));
    CHECK(scene.Runs(Upper, idle) && scene.graph->RetiredLayers().Size() == 1);
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

TEST(AnimationGraphLayer_TheLastChangeWins) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    const uint32 sword = scene.TakeHold(7.0f);
    REQUIRE(scene.StartLayer(idle) && scene.Update(0.125));
    REQUIRE(scene.SetLayer(Upper, rifle) && scene.SetLayer(Upper, sword));
    CHECK(Near(scene.Slide(0.125), 7.0f, PlayTolerance));
    // 끼운 적이 없는 것은 물러나지도 않는다.
    CHECK(scene.graph->RetiredLayers().Size() == 1);
}

TEST(AnimationGraphLayer_TheSameGraphDoesNotRestart) {
    LayerScene scene;
    const uint32 walk = scene.TakeSlider();
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(walk));
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    REQUIRE(scene.SetLayer(Upper, walk));
    CHECK(Near(scene.Slide(0.125), 3.0f, PlayTolerance));

    // 기다리던 것만 취소한다.
    REQUIRE(scene.SetLayer(Upper, rifle) && scene.SetLayer(Upper, walk));
    CHECK(Near(scene.Slide(0.125), 4.0f, PlayTolerance));
    REQUIRE(scene.SetLayer(Upper, rifle) && scene.ResetLayer(Upper));
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance));
    CHECK(scene.graph->RetiredLayers().IsEmpty());
}

TEST(AnimationGraphLayer_ResetKeepsTheLayer) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 walk = scene.TakeSlider();
    REQUIRE(scene.StartLayer(idle, {0.25f, {}}) && scene.Update(0.125));
    REQUIRE(scene.SetLayer(Upper, walk));
    // 기다리던 것도 끼운다.
    scene.graph->Reset();
    CHECK(scene.Runs(Upper, walk));
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
    scene.graph->Reset();
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
}

// --- 거부 ---

TEST(AnimationGraphLayer_RejectsUnknownPaths) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    scene.AddOutput();
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.Layer(idle, Upper);
    (void)scene.CallGraph(idle, "Fixed");
    REQUIRE(scene.Start() && scene.Update(0.125));
    for (const StringView path :
         {StringView("Fixed"), StringView("Lower"), StringView("/Upper"), StringView("Upper/"),
          StringView("Upper/Upper"), StringView("Lower/Upper"), StringView("")}) {
        CHECK(scene.Status(path, idle) == AnimationLayerStatus::NotFound);
    }

    CHECK(scene.Status(Upper, idle) == AnimationLayerStatus::Accepted);
}

TEST(AnimationGraphLayer_RejectsOtherSignatures) {
    LayerScene scene;
    REQUIRE(scene.AddHold(1.0f));
    const uint32 base = scene.TakePassGraph("Base");
    const uint32 extra = scene.TakePassGraph("Other");
    // 입력을 쓰지 않는 그래프는 괜찮다. 파라미터는 더 가져도 된다.
    const uint32 alone = scene.TakeClipGraph(0);
    const auto withParameter = [&](StringView name, AnimationValueType type) noexcept {
        (void)scene.Param(name, type, Slot());
        return scene.TakeClipGraph(0);
    };
    (void)scene.Amount("Speed", 0.0f);
    (void)scene.Amount("More", 0.0f);
    const uint32 both = scene.TakePassGraph("Base");
    const uint32 other = withParameter("Rate", AnimationValueType::Float);
    const uint32 integer = withParameter("Speed", AnimationValueType::Int);

    scene.AddOutput();
    (void)scene.Blend(2, 4, scene.t.Constant(0.5f));
    (void)scene.Layer(base, Upper, {{"Base", 3}});
    (void)scene.PlayClip(0);
    (void)scene.Layer(both, "Lower", {{"Base", 5}},
                      {{"Speed", AnimationValueType::Float, scene.t.Constant(1.0f)}});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start() && scene.Update(0.125));

    const auto refuses = [&](StringView path, uint32 graph, AnimationLayerStatus status,
                             StringView name) noexcept {
        const AnimationLayerResult result = scene.Put(path, scene.BindCalled(graph));
        return result.status == status && result.name == scene.N(name);
    };
    CHECK(refuses(Upper, extra, AnimationLayerStatus::ExtraInput, "Other"));
    CHECK(refuses("Lower", other, AnimationLayerStatus::MissingParameter, "Speed"));
    CHECK(refuses("Lower", integer, AnimationLayerStatus::ParameterType, "Speed"));
    // 거부하면 아무것도 바뀌지 않는다.
    REQUIRE(scene.Update(0.125));
    CHECK(scene.Runs(Upper, base) && scene.Runs("Lower", both));
    CHECK(scene.SetLayer(Upper, alone) && scene.SetLayer(Upper, both));
}

TEST(AnimationGraphLayer_RejectsOtherSkeletons) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    REQUIRE(scene.StartLayer(idle));
    const AnimationGraphData& source = *scene.calledData[idle];
    auto copy = SharedPtr<AnimationGraphData>::TryMake(scene.Memory(), scene.Memory());
    REQUIRE(copy);
    AnimationGraphData& other = *copy.Value();
    other.program = source.program;
    REQUIRE(other.clips.TryAppend(source.clips.View()) &&
            other.blends.TryAppend(source.blends.View()));
    other.skeleton = AssetId{GraphGuid(100)};
    scene.meshSkeleton = other.skeleton;
    auto made =
        scene.BindData(SharedPtr<const AnimationGraphData>(Move(copy.Value())), scene.Memory());
    REQUIRE(made);
    CHECK(scene.Put(Upper, made.Value()).status == AnimationLayerStatus::Skeleton);
}

TEST(AnimationGraphLayer_RejectsGraphsAroundIt) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    scene.AddOutput();
    (void)scene.Layer(idle, "In");
    const uint32 middle = scene.TakeGraph();
    // middle을 다시 부르는 그래프다.
    scene.AddOutput();
    (void)scene.CallGraph(middle, "Again");
    const uint32 around = scene.TakeGraph();
    scene.AddOutput();
    (void)scene.CallGraph(middle, "Middle");
    REQUIRE(scene.Start() && scene.Update(0.125));
    CHECK(scene.Status("Middle/In", middle) == AnimationLayerStatus::Recursive);
    CHECK(scene.Status("Middle/In", around) == AnimationLayerStatus::Recursive);
}

TEST(AnimationGraphLayer_DepthIsLimited) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    // chains[n]은 n겹을 더 부른다.
    uint32 chains[AnimationMaxCallDepth + 1] = {idle};
    for (uint32 depth = 1; depth <= AnimationMaxCallDepth; ++depth) {
        scene.AddOutput();
        (void)scene.CallGraph(chains[depth - 1], "Next");
        chains[depth] = scene.TakeGraph();
    }

    REQUIRE(scene.StartLayer(idle) && scene.Update(0.125));
    CHECK(scene.Status(Upper, chains[AnimationMaxCallDepth]) == AnimationLayerStatus::TooDeep);
    CHECK(scene.Status(Upper, chains[AnimationMaxCallDepth - 1]) == AnimationLayerStatus::Accepted);
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
}

// 단위가 255개인 그래프를 넣는다. 주 그래프와 더하면 상한이다.
TEST(AnimationGraphLayer_UnitsAreLimited) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    // 깊이의 상한에 먼저 걸리지 않게 넓게 만든다. 단위는 5, 21, 127, 255개다.
    uint32 tree = idle;
    for (const uint32 calls : {4u, 4u, 6u, 2u}) {
        tree = scene.TakeFan(tree, calls);
    }

    scene.AddOutput();
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.Layer(idle, "In");
    (void)scene.CallGraph(idle, "Extra");
    const uint32 pair = scene.TakeGraph();
    REQUIRE(scene.StartLayer(idle) && scene.Update(0.125));
    // 기다리는 것도 센다. 사라질 것은 세지 않는다.
    CHECK(scene.Status(Upper, tree) == AnimationLayerStatus::Accepted);
    REQUIRE(scene.SetLayer(Upper, pair));
    CHECK(scene.Status("Upper/In", tree) == AnimationLayerStatus::TooMany);
    CHECK(scene.Status(Upper, tree) == AnimationLayerStatus::Accepted);
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance) && scene.Runs(Upper, tree));
}

// Upper에는 단위가 128개인 그래프가, Lower에는 하나인 그래프가 돈다.
struct CancelScene : LayerScene {
    CancelScene() noexcept {
        idle = TakeHold(1.0f);
        half = idle;
        for (const uint32 calls : {4u, 4u, 6u}) {
            half = TakeFan(half, calls);
        }

        AddOutput();
        (void)CallGraph(half, "Half");
        more = TakeGraph();
        AddOutput();
        (void)Blend(2, 3, t.Constant(0.5f));
        (void)Layer(more, Upper);
        (void)Layer(idle, "Lower");
    }

    uint32 idle = 0;
    // 단위가 127개와 128개다.
    uint32 half = 0;
    uint32 more = 0;
};

// 바꾸기를 취소할 때도 센다. 기다리는 동안 다른 레이어가 커졌을 수 있다.
TEST(AnimationGraphLayer_CancelingCountsUnits) {
    CancelScene scene;
    REQUIRE(scene.Start() && scene.Update(0.125));
    REQUIRE(scene.SetLayer(Upper, scene.idle) && scene.SetLayer("Lower", scene.more));
    CHECK(scene.Status(Upper, scene.more) == AnimationLayerStatus::TooMany);
    CHECK(scene.Put(Upper, {}).status == AnimationLayerStatus::TooMany);
    REQUIRE(scene.Update(0.125));
    // 취소를 거부하면 기다리던 것이 들어간다.
    CHECK(scene.Runs(Upper, scene.idle) && scene.Runs("Lower", scene.more));

    CancelScene other;
    REQUIRE(other.Start() && other.Update(0.125));
    REQUIRE(other.SetLayer(Upper, other.idle) && other.SetLayer("Lower", other.more));
    REQUIRE(other.ResetLayer("Lower") && other.ResetLayer(Upper) && other.Update(0.125));
    CHECK(other.Runs(Upper, other.more) && other.Runs("Lower", other.idle));
    CHECK(other.graph->RetiredLayers().IsEmpty());
}

// 취소도 다음 갱신에 쓸 자리를 잡는다. 못 잡으면 기다리던 것이 그대로다.
TEST(AnimationGraphLayer_CancelingReservesUnits) {
    CancelScene scene;
    REQUIRE(scene.Start());
    const auto small = scene.BindCalled(scene.idle);
    const auto large = scene.BindCalled(scene.half);
    NFailAllocator failing(scene.Memory());
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    REQUIRE(instance.Update(step) && instance.SetLayer(scene.N(Upper), small) &&
            instance.SetLayer(scene.N("Lower"), large));
    failing.FailOnAttempt(1);
    const auto refused = instance.SetLayer(scene.N(Upper), {});
    failing.DisableFailure();
    CHECK(!refused && refused.Error() == ErrorCode::OutOfMemory);

    const auto canceled = instance.SetLayer(scene.N(Upper), {});
    REQUIRE(canceled && canceled.Value().IsAccepted());
    failing.FailFromAttempt(1);
    const bool updated = instance.Update(step).IsOk();
    const uint64 attempts = failing.Attempts();
    failing.DisableFailure();
    CHECK(updated && attempts == 0);
    const AnimationGraphBinding* const upper = instance.FindGraph(scene.N(Upper));
    REQUIRE(upper != nullptr);
    CHECK(&upper->Data() == scene.calledData[scene.more].Get());
}

// --- 기다리는 동안 ---

// Upper는 가만히 있는 그래프이고, locomotion은 요청 Go가 오면 One에서 Two로 가는 상태 기계다. 그
// 상태 기계는 Outer의 처음 상태 안에 있다. 처음 상태에 들어가며 안쪽을 되돌려도 요청이 남아야 한다.
struct RequestScene : LayerScene {
    RequestScene() noexcept {
        idle = TakeHold(1.0f);
        const uint32 command = t.Command(AnimationTransitionRequestedNodeKey, {});
        CommandProperties<AnimationTransitionRequestedProperties>(
            [](NodePropertyWriter& writer) noexcept { return writer.WriteText("name", "Go"); });
        AddOutput();
        MachineOptions outer;
        outer.name = "Outer";
        const uint32 start = machine.State("Start");
        const uint32 inputs[] = {2};
        (void)machine.Add(start, inputs, outer);
        ClearMachine();
        const uint32 one = Hold("One", 2.0f);
        const uint32 two = Hold("Two", 3.0f);
        (void)machine.Go(one, two, MakeCondition(t, TableBuilder::Result(command), {command}));
        (void)AddMachine();
        locomotion = TakeGraph();
    }

    bool Request() noexcept {
        AnimationTransitionRequestOptions options;
        options.lifetime = 4.0f;
        return graph->RequestTransition(N("Go"), options, worldSeconds).IsOk();
    }

    uint32 idle = 0;
    uint32 locomotion = 0;
};

TEST(AnimationGraphLayer_RequestsReachTheWaitingLayer) {
    RequestScene scene;
    REQUIRE(scene.StartLayer(scene.idle) && scene.Advance(0.125));
    REQUIRE(scene.SetLayer(Upper, scene.locomotion) && scene.Request());
    // 읽는 함수는 보이는 것을 본다.
    CHECK(!scene.graph->CurrentState(scene.N("Upper/Main")));
    REQUIRE(scene.Advance(0.125));
    CHECK(scene.IsIn("Two", "Upper/Main"));

    RequestScene cleared;
    REQUIRE(cleared.StartLayer(cleared.idle) && cleared.Advance(0.125));
    REQUIRE(cleared.SetLayer(Upper, cleared.locomotion) && cleared.Request());
    cleared.graph->ClearTransitionRequests(cleared.N("Go"));
    REQUIRE(cleared.Advance(0.125));
    CHECK(cleared.IsIn("One", "Upper/Main"));
}

// 끼운 갱신이 실패해도 새 레이어의 첫 갱신이다.
TEST(AnimationGraphLayer_RequestsSurviveAFailedUpdate) {
    RequestScene scene;
    REQUIRE(scene.StartLayer(scene.idle));
    NFailAllocator failing(scene.Memory());
    bool updated = false;
    uint64 failures = 0;
    constexpr uint64 MaxAttempts = 512;
    for (uint64 attempt = 1; attempt < MaxAttempts && !updated; ++attempt) {
        auto made = SharedPtr<AnimationGraphInstance>::TryMake(scene.Memory(), failing);
        REQUIRE(made && made.Value()->Initialize(scene.binding));
        scene.graph = Move(made.Value());
        REQUIRE(scene.Advance(0.125));
        REQUIRE(scene.SetLayer(Upper, scene.locomotion) && scene.Request());
        failing.FailOnAttempt(attempt);
        updated = scene.Advance(0.125);
        failing.DisableFailure();
        failures += updated ? 0 : 1;
        REQUIRE(updated || scene.Advance(0.125));
        CHECK(scene.IsIn("Two", "Upper/Main"));
        scene.graph.Reset();
    }

    CHECK(updated && failures > 0);
}

TEST(AnimationGraphLayer_ParametersReachBothLayers) {
    LayerScene scene;
    REQUIRE(scene.AddHold(0.0f) && scene.AddHold(8.0f) && scene.AddHold(4.0f));
    const auto mixTo = [&](uint32 clip) noexcept {
        const AnimationValueRef amount = scene.Amount();
        const AnimationValueRef given = scene.Amount("Given", 0.0f);
        scene.AddOutput();
        (void)scene.Blend(2, 5, given);
        (void)scene.Blend(3, 4, amount);
        (void)scene.PlayClip(0);
        (void)scene.PlayClip(clip);
        (void)scene.PlayClip(0);
        return scene.TakeGraph();
    };
    const uint32 first = mixTo(1);
    const uint32 second = mixTo(2);
    scene.AddOutput();
    (void)scene.Layer(first, Upper, {},
                      {{"Given", AnimationValueType::Float, scene.t.Constant(0.0f)}});
    REQUIRE(scene.Start() && scene.Update(0.125));

    CHECK(scene.SetFloat("Upper/Amount", 0.5f) == ErrorCode::None);
    CHECK(Near(scene.Slide(0.125), 4.0f, PlayTolerance));
    REQUIRE(scene.SetLayer(Upper, second));
    // 새 레이어는 자기 기본값에서 시작한다. 기다리는 동안 준 값은 둘 다 받는다.
    CHECK(scene.GetFloat("Upper/Amount") == 0.5f);
    CHECK(scene.SetFloat("Upper/Amount", 0.25f) == ErrorCode::None);
    CHECK(scene.GetFloat("Upper/Amount") == 0.25f);
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    CHECK(scene.GetFloat("Upper/Amount") == 0.25f);

    CHECK(scene.SetFloat("Upper/Given", 1.0f) == ErrorCode::Unsupported);
    CHECK(scene.GetFloat("Upper/Given") == 0.0f);
    CHECK(scene.SetFloat("Upper/Other", 1.0f) == ErrorCode::NotFound);
    CHECK(scene.SetFloat("Lower/Amount", 1.0f) == ErrorCode::NotFound);
    CHECK(scene.SetFloat("Amount", 1.0f) == ErrorCode::NotFound);
    const auto wrong =
        scene.graph->SetParameter(scene.N("Upper/Amount"), AnimationValueType::Int, Slot());
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
}

TEST(AnimationGraphLayer_MainParametersNeedNoPath) {
    LayerScene scene;
    REQUIRE(scene.AddHold(0.0f) && scene.AddHold(8.0f));
    const AnimationValueRef amount = scene.Amount();
    scene.AddOutput();
    (void)scene.Blend(2, 3, amount);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    REQUIRE(scene.SetFloat("Amount", 0.5f) == ErrorCode::None);
    CHECK(scene.GetFloat("Amount") == 0.5f);
    REQUIRE(scene.graph->Update(AnimationGraphStep()) && scene.Evaluate());
    CHECK(Near(scene.X(), 4.0f, PlayTolerance));
}

// Upper가 부를 수 있는, 레이어 In이 있는 그래프다.
struct NestedScene : LayerScene {
    NestedScene() noexcept {
        idle = TakeHold(1.0f);
        rifle = TakeHold(5.0f);
        sword = TakeHold(7.0f);
        AddOutput();
        (void)Layer(idle, "In");
        nested = TakeGraph();
    }

    uint32 idle = 0;
    uint32 rifle = 0;
    uint32 sword = 0;
    uint32 nested = 0;
};

// 막 바꾼 레이어 안의 레이어도 바로 바꾼다.
TEST(AnimationGraphLayer_PathsFollowTheWaitingLayer) {
    NestedScene scene;
    REQUIRE(scene.StartLayer(scene.idle) && scene.Update(0.125));
    CHECK(scene.Status("Upper/In", scene.rifle) == AnimationLayerStatus::NotFound);
    REQUIRE(scene.SetLayer(Upper, scene.nested) && scene.SetLayer("Upper/In", scene.rifle));
    CHECK(scene.graph->FindGraph(scene.N("Upper/In")) == nullptr);
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance));
    CHECK(scene.Runs(Upper, scene.nested) && scene.Runs("Upper/In", scene.rifle));

    // 사라질 레이어 안의 것은 찾지 못한다.
    REQUIRE(scene.SetLayer(Upper, scene.sword));
    CHECK(scene.Status("Upper/In", scene.sword) == AnimationLayerStatus::NotFound);
    CHECK(Near(scene.Slide(0.125), 7.0f, PlayTolerance));
    // 물러난 것은 겹친 두 그래프와 처음의 것이다.
    CHECK(scene.graph->RetiredLayers().Size() == 3);
}

TEST(AnimationGraphLayer_ChangingTheOuterLayerDropsInnerChanges) {
    NestedScene scene;
    REQUIRE(scene.StartLayer(scene.nested) && scene.Update(0.125));
    REQUIRE(scene.SetLayer("Upper/In", scene.rifle) && scene.SetLayer(Upper, scene.sword));
    // 바깥을 되돌려도 안쪽에서 기다리던 것은 돌아오지 않는다.
    REQUIRE(scene.ResetLayer(Upper));
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    CHECK(scene.Runs("Upper/In", scene.idle) && scene.graph->RetiredLayers().IsEmpty());

    // 따로 바꾼 안쪽은 바깥에 같은 그래프를 넣어도 그대로다.
    REQUIRE(scene.SetLayer("Upper/In", scene.rifle) && scene.SetLayer(Upper, scene.nested));
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance));
}

} // namespace animation_graph_layer_change_tests
