#include "AnimationGraphLayerTestScene.h"
#include "AnimationNodeExtensionProbes.h"

#include <AnimationGraph/AnimationNodeInputs.h>
#include <Base/InitializerList.h>

// 노드가 디버그 표시에 상태를 보이는 자리다(Docs/Design/AnimationGraph 22.6절).
namespace animation_debug_view_tests {

using namespace animation_graph_play_test;
using namespace animation_node_probe;

struct OtherView {
    float x = 0.0f;
};

struct ShownScene : LayerScene {
    ShownScene() noexcept {
        // 장면에는 클립이 하나는 있어야 한다.
        ready = ready && nodes.Register(ShownOffsetType(), ModuleLease()).IsOk() && AddHold(1.0f);
    }

    ~ShownScene() {
        ShownOffsetNode::failsUpdate = false;
    }

    // 자기 상태를 보이는 노드만 내는 그래프다.
    uint32 TakeShown() noexcept {
        AddOutput();
        (void)t.Pose(ShownOffsetKey, {});
        return TakeGraph();
    }

    // 한 번 갱신하고 모든 노드에 x를 주어 평가한다.
    bool Step(float x) noexcept {
        const OffsetInput input{x};
        AnimationGraphEvaluation options;
        return Update(0.125) && options.inputs.Add(input) &&
               graph->Evaluate(clips.required, pose, poseChannels, options).IsOk();
    }

    template <typename View = OffsetView>
    uint32 Count() const noexcept {
        uint32 count = 0;
        graph->ForEachDebugView<View>([&](const View&) noexcept { ++count; });
        return count;
    }

    // 하나뿐인 노드의 상태다.
    OffsetView Only() const noexcept {
        OffsetView found;
        uint32 count = 0;
        graph->ForEachDebugView<OffsetView>([&](const OffsetView& view) noexcept {
            found = view;
            ++count;
        });
        CHECK(count == 1);
        return found;
    }
};

TEST(AnimationDebugView_ShowsTheStateOfTheLastUpdate) {
    ShownScene scene;
    REQUIRE(scene.ready);
    scene.AddOutput();
    (void)scene.t.Pose(ShownOffsetKey, {});
    REQUIRE(scene.Start());
    CHECK(scene.Count() == 0);
    REQUIRE(scene.Step(2.0f));
    CHECK(scene.Only().x == 2.0f && scene.Only().updates == 1);
    CHECK(scene.Count<OtherView>() == 0);
    REQUIRE(scene.Step(3.0f));
    CHECK(scene.Only().x == 3.0f && scene.Only().updates == 2);

    // 실패한 갱신의 상태는 보이지 않고, 다시 되면 보인다.
    ShownOffsetNode::failsUpdate = true;
    CHECK(!scene.Update(0.125));
    CHECK(scene.Count() == 0);
    ShownOffsetNode::failsUpdate = false;
    REQUIRE(scene.Step(4.0f));
    CHECK(scene.Only().x == 4.0f);

    scene.graph->Reset();
    CHECK(scene.Count() == 0);
    REQUIRE(scene.Step(5.0f));
    CHECK(scene.Only().x == 5.0f && scene.Only().updates == 1);
}

// 고치지 않는 방문자와 고치는 방문자를 모두 받는다.
TEST(AnimationDebugView_TakesAnyVisitor) {
    struct Sum {
        void operator()(const OffsetView& view) noexcept {
            total += view.x;
        }

        float total = 0.0f;
    };

    ShownScene scene;
    REQUIRE(scene.ready);
    scene.AddOutput();
    (void)scene.t.Pose(ShownOffsetKey, {});
    REQUIRE((scene.Start() && scene.Step(2.0f)));
    Sum sum;
    scene.graph->ForEachDebugView<OffsetView>(sum);
    scene.graph->ForEachDebugView<OffsetView>(sum);
    CHECK(sum.total == 4.0f);
    float seen = 0.0f;
    const auto look = [&](const OffsetView& view) noexcept { seen = view.x; };
    scene.graph->ForEachDebugView<OffsetView>(look);
    CHECK(seen == 2.0f);
}

// 섞는 비율이 0이라 돌지 않은 노드는 앞의 상태가 남아 있어도 보이지 않는다.
TEST(AnimationDebugView_SkipsNodesThatDidNotRun) {
    ShownScene scene;
    REQUIRE(scene.ready);
    scene.AddOutput();
    const AnimationValueRef weight = scene.Float("Weight", 0.5f);
    (void)scene.Blend(2, 3, weight);
    (void)scene.t.Pose(ShownOffsetKey, {});
    (void)scene.t.Pose(ShownOffsetKey, {});
    REQUIRE(scene.Start());
    REQUIRE(scene.Step(2.0f));
    CHECK(scene.Count() == 2);
    scene.Set(weight, Slot::FromFloat(0.0f));
    REQUIRE(scene.Step(2.0f));
    CHECK(scene.Count() == 1 && scene.Only().updates == 2);
    scene.Set(weight, Slot::FromFloat(1.0f));
    REQUIRE(scene.Step(2.0f));
    CHECK(scene.Count() == 1);
}

TEST(AnimationDebugView_ReachesCalledGraphs) {
    ShownScene scene;
    REQUIRE(scene.ready);
    const uint32 inner = scene.TakeShown();
    const uint32 fan = scene.TakeFan(inner, 3);
    scene.AddOutput();
    (void)scene.CallGraph(fan, "Fan");
    REQUIRE((scene.Start() && scene.Step(2.0f)));
    CHECK(scene.Count() == 3);
}

// 지금 끼운 레이어만 보인다.
TEST(AnimationDebugView_FollowsLayers) {
    ShownScene scene;
    REQUIRE(scene.ready);
    const uint32 shown = scene.TakeShown();
    const uint32 plain = scene.TakeHold(1.0f);
    REQUIRE((scene.StartLayer(plain) && scene.Step(2.0f)));
    CHECK(scene.Count() == 0);
    REQUIRE((scene.SetLayer(Upper, shown) && scene.Step(3.0f)));
    CHECK(scene.Only().x == 3.0f);
    REQUIRE((scene.ResetLayer(Upper) && scene.Step(4.0f)));
    CHECK(scene.Count() == 0);
}

} // namespace animation_debug_view_tests
