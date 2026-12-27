#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.h>
#include <Base/InitializerList.h>

// 재생 노드의 동기 속성과 Sync 노드다(Docs/Design/AnimationGraph 18.2절). 클립은 모두 x가 0에서 8로
// 가고 마커가 없다. 그래서 맞춘 재생은 길이가 달라도 x가 같다.
namespace animation_graph_sync_node_tests {

using namespace animation_graph_play_test;

// 1초 클립(0번)과 2초 클립(1번)이다.
template <typename Base>
struct SyncNodes : Base {
    SyncNodes() noexcept {
        CHECK(this->AddSlide(0.0f, 8.0f));
        CHECK(this->clips.AddClip(FrameRate::TryCreate(1, 2).Value(), Child,
                                  Vec3(0.0f, 10.0f, 0.0f), Vec3(8.0f, 10.0f, 0.0f)));
    }

    // 위의 Sync 노드가 정하는 그룹에 들어가는 재생이다.
    uint32 PlayInGraph(uint32 clip) noexcept {
        PlayOptions options;
        options.syncMethod = AnimationSyncMethod::Graph;
        return this->PlayClip(clip, options);
    }

    uint32 Sync(StringView group, uint32 input) noexcept {
        const uint32 node = this->t.Pose(AnimationSyncNodeKey, {input});
        this->template Properties<AnimationSyncNodeProperties>(
            [&](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("syncGroup", group).IsOk();
            });
        return node;
    }
};

using GraphScene = SyncNodes<PlayScene>;
using StateScene = SyncNodes<MachineScene>;

TEST(AnimationGraphSyncNodes_TheClipNodeJoinsItsGroup) {
    for (const StringView second : {StringView("Feet"), StringView("Hands")}) {
        GraphScene scene;
        PlayOptions options;
        options.syncMethod = AnimationSyncMethod::Group;
        options.syncGroup = "Feet";
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
        (void)scene.PlayClip(0, options);
        options.syncGroup = second;
        (void)scene.PlayClip(1, options);
        REQUIRE(scene.Start());
        // 1초 클립의 x가 1일 때 맞추지 않은 2초 클립은 0.5다.
        CHECK(Near(scene.Slide(0.125), second == "Feet" ? 1.0f : 0.75f, PlayTolerance));
    }
}

TEST(AnimationGraphSyncNodes_TheNearestSyncNodeDecides) {
    // inner는 2초 클립에 가까운 노드의 그룹이고 outer는 그 위의 것이다.
    const auto play = [](StringView outer, StringView inner) noexcept {
        GraphScene scene;
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(2, 4, scene.t.Constant(0.5f));
        (void)scene.Sync("Feet", 3);
        (void)scene.PlayInGraph(0);
        (void)scene.Sync(outer, 5);
        (void)scene.Sync(inner, 6);
        (void)scene.PlayInGraph(1);
        CHECK(scene.Start());
        return scene.Slide(0.125);
    };
    CHECK(Near(play("Feet", "Feet"), 1.0f, PlayTolerance));
    CHECK(Near(play("Hands", "Feet"), 1.0f, PlayTolerance));
    CHECK(Near(play("Feet", "Hands"), 0.75f, PlayTolerance));
}

TEST(AnimationGraphSyncNodes_ASavedPoseUsesTheHeaviestReader) {
    for (const float other : {0.5f, 0.75f}) {
        // Feet로 읽는 비율이 1 − other, Hands로 읽는 비율이 other ÷ 2다. 1초 클립은 Feet에 있다.
        GraphScene scene;
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(2, 4, scene.t.Constant(other));
        (void)scene.Sync("Feet", 3);
        (void)scene.UsePose(9);
        (void)scene.Blend(5, 7, scene.t.Constant(0.5f));
        (void)scene.Sync("Hands", 6);
        (void)scene.UsePose(9);
        (void)scene.Sync("Feet", 8);
        (void)scene.PlayInGraph(0);
        (void)scene.SavePose(10);
        (void)scene.PlayInGraph(1);
        REQUIRE(scene.Start());
        // 0.5면 저장한 2초 클립이 Feet를 이끌어 둘 다 0.5다. 0.75면 서로 다른 그룹이라 1초 클립이
        // 1까지 간다.
        const float expected = other == 0.5f ? 0.5f : 0.625f * 0.5f + 0.375f * 1.0f;
        CHECK(Near(scene.Slide(0.125), expected, PlayTolerance));
    }
}

// 출력 <- Sync <- 상태 기계다. A는 1초, B는 2초 클립이다.
struct SyncedStates : StateScene {
    explicit SyncedStates(float seconds) noexcept {
        toB = Switch("ToB");
        TransitionOptions options;
        options.seconds = seconds;
        const uint32 a = Play("A", 0);
        const uint32 b = Play("B", 1);
        for (StateClip& state : stateClips) {
            state.options.syncMethod = AnimationSyncMethod::Graph;
        }

        (void)machine.Go(a, b, toB, options);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Sync("Feet", 2);
        (void)AddMachine();
        started = Start();
        CHECK(started);
    }

    AnimationValueRef toB;
    bool started = false;
};

TEST(AnimationGraphSyncNodes_StatesOfAMachineAreMatched) {
    SyncedStates scene(1.0f);
    REQUIRE(scene.started);
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    scene.On(scene.toB);
    // 섞이는 동안에도 둘의 x가 같다.
    CHECK(Near(scene.Step(0.125), 3.0f, PlayTolerance));
    CHECK(Near(scene.Step(0.125), 4.0f, PlayTolerance));
}

TEST(AnimationGraphSyncNodes_ACutContinuesTheGroup) {
    SyncedStates scene(0.0f);
    REQUIRE(scene.started);
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    scene.On(scene.toB);
    // A의 4분의 1에서 B의 빠르기로 간다.
    CHECK(Near(scene.Step(0.125), 2.5f, PlayTolerance));
}

} // namespace animation_graph_sync_node_tests
