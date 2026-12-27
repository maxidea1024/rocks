#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationFollowProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationFollowProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseCurveProperties.h>

// 갱신을 넘어 이어지는 값 노드다(Docs/Design/AnimationGraph 14.10절).
namespace animation_graph_value_play_tests {

using namespace animation_graph_play_test;

// x가 값 노드의 결과(0에서 1)인 장면이다. outer가 0이면 그 노드를 쓰는 섞기가 숨는다.
struct ValueScene : PlayScene {
    // 값 노드를 더한 뒤 부른다. result는 결과 자리의 번호다.
    bool StartWith(uint32 command, uint32 result) noexcept {
        outer = Float("Outer", 1.0f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Blend(2, 3, outer);
        (void)PlayClip(0);
        (void)Blend(4, 5, TableBuilder::Result(result), {command});
        (void)PlayClip(0);
        (void)PlayClip(1);
        return Start();
    }

    bool AddPoses() noexcept {
        return ready && AddHold(0.0f) && AddHold(1.0f);
    }

    AnimationValueRef outer;
};

bool StartFollow(ValueScene& scene, bool constantSpeed, float speed,
                 AnimationValueRef& target) noexcept {
    if (!Must(scene.AddPoses())) {
        return false;
    }

    target = scene.Float("Target", 0.0f);
    const uint32 follow =
        scene.t.Command("Animation.Follow.Float", {target, scene.t.Constant(speed)});
    scene.CommandProperties<AnimationFollowProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("constantSpeed", constantSpeed);
    });
    return Must(scene.StartWith(follow, 0));
}

TEST(AnimationGraphValuePlay_FollowApproachesTheTarget) {
    ValueScene scene;
    AnimationValueRef target;
    REQUIRE(StartFollow(scene, false, 5.0f, target));
    scene.Set(target, 0.25f);
    // 처음에는 목표에 있다.
    CHECK(Near(scene.Slide(0.1), 0.25f, PlayTolerance));
    scene.Set(target, 0.75f);
    CHECK(Near(scene.Slide(0.1), 0.5f, PlayTolerance));
    CHECK(Near(scene.Slide(0.1), 0.625f, PlayTolerance));
    // 넘어가지 않는다.
    CHECK(Near(scene.Slide(10.0), 0.75f, PlayTolerance));
}

TEST(AnimationGraphValuePlay_FollowAtConstantSpeed) {
    ValueScene scene;
    AnimationValueRef target;
    REQUIRE(StartFollow(scene, true, 2.0f, target));
    CHECK(scene.Slide(0.1) == 0.0f);
    scene.Set(target, 1.0f);
    CHECK(Near(scene.Slide(0.125), 0.25f, PlayTolerance));
    CHECK(Near(scene.Slide(0.25), 0.75f, PlayTolerance));
    CHECK(Near(scene.Slide(0.25), 1.0f, PlayTolerance));
}

TEST(AnimationGraphValuePlay_FollowRestartsAtTheTarget) {
    ValueScene scene;
    AnimationValueRef target;
    REQUIRE(StartFollow(scene, true, 1.0f, target));
    CHECK(scene.Slide(0.1) == 0.0f);
    // 이 값을 쓰는 섞기가 숨은 동안에는 계산하지 않는다.
    scene.Set(scene.outer, 0.0f);
    scene.Set(target, 0.75f);
    CHECK(scene.Slide(0.1) == 0.0f);
    scene.Set(scene.outer, 1.0f);
    CHECK(Near(scene.Slide(0.1), 0.75f, PlayTolerance));
    scene.Set(target, 0.0f);
    scene.graph->Reset();
    CHECK(Near(scene.Slide(0.1), 0.0f, PlayTolerance));
}

TEST(AnimationGraphValuePlay_FollowVectors) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(1.0f));
    const AnimationValueRef target =
        scene.Param("Target", AnimationValueType::Vec3, Slot::FromFloat(0.0f, 0.0f, 0.0f));
    const uint32 follow =
        scene.t.Command("Animation.Follow.Vec3", {target, scene.t.Constant(1.0f)});
    scene.CommandProperties<AnimationFollowProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("constantSpeed", true);
    });
    // 벡터의 길이를 가중으로 읽는다.
    const uint32 length = scene.t.Command("Animation.Length.Vec3", {TableBuilder::Result(0)});
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, TableBuilder::Result(1), {follow, length});
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(scene.Slide(0.1) == 0.0f);
    // 성분이 아니라 거리로 1초에 1만큼 간다.
    scene.Set(target, Slot::FromFloat(2.0f, 1.0f, 2.0f));
    CHECK(Near(scene.Slide(0.25), 0.25f, PlayTolerance));
    CHECK(Near(scene.Slide(0.5), 0.75f, PlayTolerance));
}

TEST(AnimationGraphValuePlay_FollowInThePlane) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(1.0f));
    const AnimationValueRef target =
        scene.Param("Target", AnimationValueType::Vec2, Slot::FromFloat(0.0f, 0.0f));
    const uint32 follow =
        scene.t.Command("Animation.Follow.Vec2", {target, scene.t.Constant(5.0f)});
    const uint32 length = scene.t.Command("Animation.Length.Vec2", {TableBuilder::Result(0)});
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, TableBuilder::Result(1), {follow, length});
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(scene.Slide(0.1) == 0.0f);
    // 거리 1의 반씩 다가간다.
    scene.Set(target, Slot::FromFloat(0.6f, 0.8f));
    CHECK(Near(scene.Slide(0.1), 0.5f, PlayTolerance));
    CHECK(Near(scene.Slide(0.1), 0.75f, PlayTolerance));
}

TEST(AnimationGraphValuePlay_PoseCurveIsFromTheLastEvaluation) {
    ValueScene scene;
    REQUIRE(scene.AddPoses() && scene.clips.AddCurve(0, "Lead", 0.5f, 0.5f) &&
            scene.clips.AddCurve(1, "Lead", 0.5f, 0.5f));
    const uint32 curve = scene.t.Command(AnimationPoseCurveNodeKey, {});
    scene.CommandProperties<AnimationPoseCurveProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteText("name", "Lead"); });
    REQUIRE(scene.StartWith(curve, 0));
    CHECK(scene.Slide(0.1) == 0.0f);
    CHECK(Near(scene.Slide(0.1), 0.5f, PlayTolerance));
    // 되돌리면 앞 평가의 것도 잊는다.
    scene.graph->Reset();
    CHECK(scene.Slide(0.1) == 0.0f);
}

} // namespace animation_graph_value_play_tests
