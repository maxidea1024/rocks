#include "AnimationGraphPlayTestScene.h"

#include <Base/InitializerList.h>

// 저장한 pose와 초기화다(Docs/Design/AnimationGraph 14.5·14.7절).
namespace animation_graph_saved_pose_tests {

using namespace animation_graph_play_test;

TEST(AnimationGraphSavedPose_IsPlayedOnce) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.clips.AddEvent(0, 0.2f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.UsePose(4);
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(scene.UpdateEvents(0.25) == 1);
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.X(), 2.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.25), 4.0f, PlayTolerance));
    CHECK(scene.BuffersAreFree());
}

TEST(AnimationGraphSavedPose_ReadersDoNotDisturbEachOther) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(4.0f) && scene.AddHold(10.0f) &&
            scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f));
    const AnimationValueRef half = scene.t.Constant(0.5f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, half);
    // 먼저 평가되는 쪽이 저장한 것을 고쳐 쓴다.
    (void)scene.UsePose(6);
    (void)scene.Blend(4, 5, half);
    (void)scene.UsePose(6);
    (void)scene.PlayClip(1);
    (void)scene.SavePose(7);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    // (4 + (4 + 10) / 2) / 2이다.
    CHECK(Near(scene.Slide(0.1), 5.5f, PlayTolerance));
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), 0.75f, PlayTolerance));
    CHECK(Near(scene.Slide(0.1), 5.5f, PlayTolerance));
    CHECK(scene.BuffersAreFree());
}

TEST(AnimationGraphSavedPose_OneReaderMayNotEvaluate) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f));
    const AnimationValueRef weight = scene.Float("Weight", 0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    scene.Properties<AnimationTwoWayBlendProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteBool("alwaysUpdate", true); });
    (void)scene.UsePose(4);
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    float expected = 0.0f;
    for (const float value : {0.0f, 1.0f, 0.5f, 0.0f}) {
        scene.Set(weight, value);
        expected += 1.0f;
        CHECK(Near(scene.Slide(0.125), expected, PlayTolerance));
        CHECK(scene.BuffersAreFree());
    }

    CHECK(scene.graph->Buffers().Count() <= 2);
}

TEST(AnimationGraphSavedPose_UsedBranchIsNotReset) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f));
    const AnimationValueRef weight = scene.Float("Weight", 0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    scene.Properties<AnimationTwoWayBlendProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("resetOnActivate", true);
    });
    (void)scene.UsePose(4);
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    // B를 초기화하지만 같은 가지를 A가 쓰고 있다.
    scene.Set(weight, 0.5f);
    CHECK(Near(scene.Slide(0.25), 4.0f, PlayTolerance));
}

TEST(AnimationGraphSavedPose_ResetWaitsForTheBranch) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddSlide(0.0f, 8.0f));
    const AnimationValueRef outer = scene.Float("Outer", 1.0f);
    const AnimationValueRef inner = scene.Float("Inner", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    // 바깥은 B를 다시 살릴 때 초기화한다.
    (void)scene.Blend(2, 3, outer);
    scene.Properties<AnimationTwoWayBlendProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("resetOnActivate", true);
    });
    (void)scene.PlayClip(0);
    (void)scene.Blend(4, 5, inner);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    scene.Set(outer, 0.0f);
    CHECK(scene.Slide(0.25) == 0.0f);
    // 초기화를 부탁받았지만 안쪽 B는 아직 숨어 있다.
    scene.Set(outer, 1.0f);
    scene.Set(inner, 0.0f);
    CHECK(scene.Slide(0.25) == 0.0f);
    scene.Set(inner, 1.0f);
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.125), 2.0f, PlayTolerance));
}

TEST(AnimationGraphSavedPose_ClipResetsWhenRelevantAgain) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddSlide(0.0f, 8.0f));
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    PlayOptions options;
    options.resetOnRelevant = true;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1, options);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.25), 4.0f, PlayTolerance));
    scene.Set(weight, 0.0f);
    CHECK(scene.Slide(0.25) == 0.0f);
    scene.Set(weight, 1.0f);
    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
}

} // namespace animation_graph_saved_pose_tests
