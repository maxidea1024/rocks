#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>
#include <Animation/BranchFilter.generated.h>
#include <Animation/BranchFilter.h>

// 갱신에서 모이는 root motion과 이벤트다(Docs/Design/AnimationGraph 14.5·14.6절).
namespace animation_graph_motion_tests {

using namespace animation_graph_play_test;

// 1초에 root가 x로 10과 20만큼 가는 클립 둘과 움직이지 않는 클립이다.
struct MotionScene : PlayScene {
    MotionScene() noexcept {
        REQUIRE(ready && clips.AddMover(1, 1, 10.0f) && clips.AddMover(1, 1, 20.0f) &&
                AddHold(0.0f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
    }

    // 0.5초의 이동이다. 움직인 재생이 없으면 −1이다.
    float Moved() noexcept {
        const Optional<Transform3f> moved = UpdateRootMotion(0.5);
        return moved ? moved->translation.x : -1.0f;
    }
};

inline constexpr float MotionTolerance = 1.0e-3f;

TEST(AnimationGraphMotion_ClipMovesTheRoot) {
    MotionScene scene;
    REQUIRE(scene.ready);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Moved(), 5.0f, MotionTolerance));
    // 뽑았으므로 pose의 root는 서 있다.
    REQUIRE(scene.Evaluate());
    CHECK(scene.X(Root) == 0.0f);
    // 뽑지 않으면 pose에 남는다.
    REQUIRE(scene.Update(0.25) && scene.Evaluate());
    CHECK(!scene.graph->RootMotion());
    CHECK(Near(scene.X(Root), 7.5f, MotionTolerance));
}

TEST(AnimationGraphMotion_NegativeRateMovesBack) {
    MotionScene scene;
    REQUIRE(scene.ready);
    (void)scene.PlayClip(0, scene.t.Constant(-1.0f), scene.t.Constant(0.0f), {});
    REQUIRE(scene.Start());
    CHECK(Near(scene.Moved(), -5.0f, MotionTolerance));
    // 처음을 지나 끝에서 이어 간다.
    CHECK(Near(scene.Moved(), -5.0f, MotionTolerance));
    CHECK(Near(scene.Moved(), -5.0f, MotionTolerance));
}

TEST(AnimationGraphMotion_TwoPosesShareTheWeight) {
    MotionScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef weight = scene.Float("Weight", 0.25f);
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Moved(), 6.25f, MotionTolerance));
    scene.Set(weight, 1.0f);
    CHECK(Near(scene.Moved(), 10.0f, MotionTolerance));
}

TEST(AnimationGraphMotion_StillPosesTakeTheirShare) {
    MotionScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef weight = scene.Float("Weight", 0.25f);
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(2);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Moved(), 1.25f, MotionTolerance));
    // 움직이는 재생이 하나도 없다.
    scene.Set(weight, 0.0f);
    CHECK(scene.Moved() == -1.0f);
}

TEST(AnimationGraphMotion_ManyPosesDoNotInflate) {
    MotionScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef one = scene.t.Constant(1.0f);
    (void)scene.t.Pose(AnimationMultiBlendNodeKey, {2, 3}, {one, one});
    scene.Properties<AnimationMultiBlendProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteBool("normalize", false); });
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Moved(), 7.5f, MotionTolerance));
}

// branch를 덮는 층을 0.5로 섞은 이동이다. 바탕은 5, 층은 10이다.
float LayeredMotion(StringView branch) noexcept {
    MotionScene scene;
    if (!Must(scene.ready)) {
        return -1.0f;
    }

    Array<Array<uint8>> branches(scene.Memory());
    CHECK(branches.TryPushBack(scene.Record<BranchFilter>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteText("boneName", branch).IsOk();
    })));
    Array<Array<uint8>> layers(scene.Memory());
    CHECK(layers.TryPushBack(
        scene.Record<AnimationPoseLayer>([&](NodePropertyWriter& writer) noexcept {
            return writer
                .WriteRecordArray("branches", GeneratedType<BranchFilter>::Schema(),
                                  branches.View())
                .IsOk();
        })));
    (void)scene.t.Pose(AnimationLayeredBlendNodeKey, {2, 3}, {scene.t.Constant(0.5f)});
    scene.Properties<AnimationLayeredBlendProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteRecordArray("layers", GeneratedType<AnimationPoseLayer>::Schema(),
                                       layers.View());
    });
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    return Must(scene.Start()) ? scene.Moved() : -1.0f;
}

TEST(AnimationGraphMotion_LayersMoveByTheRootBone) {
    CHECK(Near(LayeredMotion("root"), 7.5f, MotionTolerance));
    CHECK(Near(LayeredMotion("child"), 5.0f, MotionTolerance));
}

TEST(AnimationGraphMotion_AdditiveDoesNotMove) {
    MotionScene scene;
    REQUIRE(scene.ready);
    (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {scene.t.Constant(1.0f)});
    (void)scene.PlayClip(0);
    (void)scene.t.Pose(AnimationMakeAdditiveNodeKey, {4, 5}, {}, {},
                       AnimationPoseSpace::LocalAdditive);
    (void)scene.PlayClip(2);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Moved(), 5.0f, MotionTolerance));
}

TEST(AnimationGraphMotion_SavedPoseMovesByTheSum) {
    MotionScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef weight = scene.Float("Weight", 0.5f);
    (void)scene.Blend(2, 3, weight);
    (void)scene.UsePose(4);
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Moved(), 5.0f, MotionTolerance));
    scene.Set(weight, 0.125f);
    CHECK(Near(scene.Moved(), 5.0f, MotionTolerance));
}

// --- 이벤트 ---

TEST(AnimationGraphEvents_AreFilteredByTheWeight) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(1.0f) &&
            scene.clips.AddEvent(0, 0.2f) && scene.clips.AddEvent(1, 0.2f));
    for (uint32 clip = 0; clip < 2; ++clip) {
        scene.clips.Clip(clip).events[0].triggerWeightThreshold = 0.5f;
    }

    const AnimationValueRef inner = scene.Float("Inner", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    // 클립 1의 가중은 0.75 × Inner다.
    (void)scene.Blend(2, 3, scene.t.Constant(0.75f));
    (void)scene.PlayClip(0);
    (void)scene.Blend(4, 5, inner);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    REQUIRE(scene.UpdateEvents(0.5) == 1);
    CHECK(scene.graph->Events()[0].source == scene.data->clips[1].data.Get() &&
          scene.graph->Events()[0].eventIndex == 0);
    // 다음 갱신에 앞의 것이 남지 않는다.
    CHECK(scene.UpdateEvents(0.25) == 0);
    scene.Set(inner, 0.5f);
    CHECK(scene.UpdateEvents(0.5) == 0);
}

TEST(AnimationGraphEvents_NegativeRatePassesBackwards) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.clips.AddEvent(0, 0.2f) &&
            scene.clips.AddEvent(0, 0.9f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0, scene.t.Constant(-1.0f), scene.t.Constant(0.0f), {});
    REQUIRE(scene.Start());
    // 끝에서 시작해 0.75, 0.375, 0.125로 간다.
    REQUIRE(scene.UpdateEvents(0.25) == 1);
    CHECK(scene.graph->Events()[0].eventIndex == 1);
    CHECK(scene.UpdateEvents(0.375) == 0);
    REQUIRE(scene.UpdateEvents(0.25) == 1);
    CHECK(scene.graph->Events()[0].eventIndex == 0);
}

// 저장한 pose를 (1 − weightOfSecond)와 weightOfSecond로 나눠 읽을 때 나온, 0.6보다 가벼우면
// 거르는 이벤트의 수다.
usize SavedPoseEvents(float weightOfSecond) noexcept {
    PlayScene scene;
    if (!Must(scene.ready && scene.AddHold(0.0f) && scene.clips.AddEvent(0, 0.2f))) {
        return 0;
    }

    scene.clips.Clip(0).events[0].triggerWeightThreshold = 0.6f;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(weightOfSecond));
    (void)scene.UsePose(4);
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    return Must(scene.Start()) ? scene.UpdateEvents(0.5) : 0;
}

TEST(AnimationGraphEvents_SavedPoseTakesTheLargerWeight) {
    CHECK(SavedPoseEvents(0.25f) == 1);
    CHECK(SavedPoseEvents(0.75f) == 1);
    // 이동과 달리 더하지 않는다.
    CHECK(SavedPoseEvents(0.5f) == 0);
}

TEST(AnimationGraphEvents_SavedPoseFollowsTheLargerReader) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.clips.AddEvent(0, 0.0f, 1.0f));
    const AnimationValueRef condition =
        scene.Param("Condition", AnimationValueType::Bool, Slot::FromBool(true));
    const AnimationValueRef second = scene.t.Constant(1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationSelectByBoolNodeKey, {2, 3}, {condition, second, second});
    (void)scene.UsePose(4);
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    REQUIRE(scene.UpdateEvents(0.1) == 1);
    CHECK(!scene.graph->Events()[0].fromInactive);
    // 나가는 쪽이 0.75, 들어오는 쪽이 0.25다.
    scene.Set(condition, Slot::FromBool(false));
    REQUIRE(scene.UpdateEvents(0.25) == 1);
    CHECK(scene.graph->Events()[0].fromInactive);
    REQUIRE(scene.UpdateEvents(0.5) == 1);
    CHECK(!scene.graph->Events()[0].fromInactive);
}

TEST(AnimationGraphEvents_AreNotCollectedWithoutAsking) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.clips.AddEvent(0, 0.2f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start() && scene.Update(0.5));
    CHECK(scene.graph->Events().IsEmpty());
}

// 참이면 클립 0, 거짓이면 클립 1을 1초에 걸쳐 고른다.
struct SelectEventScene : PlayScene {
    explicit SelectEventScene(bool sameClip) noexcept {
        // 구간 이벤트는 늘 걸쳐 있다.
        REQUIRE(ready && AddHold(0.0f) && AddHold(1.0f) && clips.AddEvent(0, 0.0f, 1.0f) &&
                clips.AddEvent(1, 0.0f, 1.0f));
        condition = Param("Condition", AnimationValueType::Bool, Slot::FromBool(true));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        const AnimationValueRef second = t.Constant(1.0f);
        (void)t.Pose(AnimationSelectByBoolNodeKey, {2, 3}, {condition, second, second});
        (void)PlayClip(0);
        (void)PlayClip(sameClip ? 0 : 1);
        started = Start();
        CHECK(started);
    }

    AnimationValueRef condition;
    bool started = false;
};

TEST(AnimationGraphEvents_LeavingBranchIsMarked) {
    SelectEventScene scene(false);
    REQUIRE(scene.started);
    REQUIRE(scene.UpdateEvents(0.1) == 1);
    CHECK(!scene.graph->Events()[0].fromInactive);
    scene.Set(scene.condition, Slot::FromBool(false));
    REQUIRE(scene.UpdateEvents(0.25) == 2);
    for (const QueuedClipEvent& event : scene.graph->Events()) {
        CHECK(event.isState &&
              event.fromInactive == (event.source == scene.data->clips[0].data.Get()));
    }
}

TEST(AnimationGraphEvents_TheActiveBranchWins) {
    SelectEventScene scene(true);
    REQUIRE(scene.started);
    REQUIRE(scene.UpdateEvents(0.1) == 1);
    scene.Set(scene.condition, Slot::FromBool(false));
    // 두 노드가 같은 구간 이벤트를 냈다.
    REQUIRE(scene.UpdateEvents(0.25) == 1);
    CHECK(!scene.graph->Events()[0].fromInactive);
}

} // namespace animation_graph_motion_tests
