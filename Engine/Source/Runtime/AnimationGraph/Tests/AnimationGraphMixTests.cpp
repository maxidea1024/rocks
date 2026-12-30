#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.h>

// 둘 섞기와 여럿 섞기, 섞는 가중의 입력이다(Docs/Design/AnimationGraph 14.8·14.9절).
namespace animation_graph_mix_tests {

using namespace animation_graph_play_test;

// child가 도는 클립이다.
bool AddTurn(PlayScene& scene, const Vec3& to, const Quat& rotation) noexcept {
    return scene.clips.AddClip(FrameRate::TryCreate(1, 1).Value(), Child, Vec3(0.0f, 10.0f, 0.0f),
                               to, rotation);
}

TEST(AnimationGraphMix_TwoPosesAreBlendedLikeTheFunction) {
    PlayScene scene;
    REQUIRE(scene.ready &&
            AddTurn(scene, Vec3(4.0f, 8.0f, 1.0f), Quat(0.0f, 0.0f, 0.70710678f, 0.70710678f)) &&
            AddTurn(scene, Vec3(-2.0f, 3.0f, 0.0f), Quat(0.6f, 0.0f, 0.0f, 0.8f)) &&
            scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f) &&
            scene.clips.AddCurve(1, "Smile", 3.0f, 3.0f) &&
            scene.clips.AddCurve(1, "Blink", 4.0f, 4.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.25f));
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start() && scene.Update(0.5) && scene.Evaluate());
    Array<Transform3f> first(scene.Memory());
    Array<Transform3f> second(scene.Memory());
    scene.EvaluateClip(0, 0.5, first);
    scene.EvaluateClip(1, 0.5, second);
    BlendTwoPoses(first.View(), second.View(), 0.75f, scene.clips.required.Evaluate(),
                  first.View());
    CHECK(scene.SameNormalized(first));
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), 1.5f, PlayTolerance));
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Blink")), 1.0f, PlayTolerance));
    CHECK(scene.BuffersAreFree());
}

TEST(AnimationGraphMix_OnePosePassesThrough) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(3.0f) && scene.AddHold(7.0f));
    const AnimationValueRef weight = scene.Float("Weight", 0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(scene.Slide(0.1) == 3.0f);
    scene.Set(weight, 1.0f);
    CHECK(scene.Slide(0.1) == 7.0f);
    // 0에서 1로 자른다.
    scene.Set(weight, 5.0f);
    CHECK(scene.Slide(0.1) == 7.0f);
    scene.Set(weight, -5.0f);
    CHECK(scene.Slide(0.1) == 3.0f);
    // 하나만 평가하고 그 버퍼를 끝까지 넘긴다.
    CHECK(scene.graph->Buffers().Count() == 1);
}

// 가중 0으로 숨었다가 다시 보이는 B의 시간을 잰다. B는 0.25, 0.25를 재생하고 0.5 동안 숨은 뒤
// 0.125를 더 재생한다.
float TimeAfterHiding(bool resetOnActivate, bool alwaysUpdate) noexcept {
    PlayScene scene;
    if (!Must(scene.ready && scene.AddHold(0.0f) && scene.AddSlide(0.0f, 8.0f))) {
        return -1.0f;
    }

    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    scene.Properties<AnimationTwoWayBlendProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("resetOnActivate", resetOnActivate) &&
               writer.WriteBool("alwaysUpdate", alwaysUpdate);
    });
    PlayOptions options;
    options.loop = false;
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1, options);
    if (!Must(scene.Start() && scene.Update(0.125) && scene.Update(0.125))) {
        return -1.0f;
    }

    scene.Set(weight, 0.0f);
    if (!Must(scene.Update(0.5) && scene.Evaluate())) {
        return -1.0f;
    }

    CHECK(scene.X() == 0.0f);
    scene.Set(weight, 1.0f);
    return scene.Slide(0.125) / 8.0f;
}

TEST(AnimationGraphMix_HiddenInputs) {
    // 숨은 동안 멈췄다가 이어 간다.
    CHECK(Near(TimeAfterHiding(false, false), 0.375f, PlayTolerance));
    CHECK(Near(TimeAfterHiding(true, false), 0.125f, PlayTolerance));
    CHECK(Near(TimeAfterHiding(false, true), 0.875f, PlayTolerance));
    // 숨은 동안 진행해도 다시 보이면 처음부터다.
    CHECK(Near(TimeAfterHiding(true, true), 0.125f, PlayTolerance));
}

struct MultiOptions {
    bool normalize = true;
    float scale = 1.0f;
    float bias = 0.0f;
};

uint32 BlendThree(PlayScene& scene, const AnimationValueRef (&weights)[3],
                  const MultiOptions& options) noexcept {
    const uint32 node =
        scene.t.Pose(AnimationMultiBlendNodeKey, {2, 3, 4}, {weights[0], weights[1], weights[2]});
    scene.Properties<AnimationMultiBlendProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteInteger("inputCount", 3) &&
               writer.WriteBool("normalize", options.normalize) &&
               writer.WriteFloat("scale", options.scale) && writer.WriteFloat("bias", options.bias);
    });
    return node;
}

// 세 자세 1, 10, 100을 준 가중으로 섞은 x다.
float MixThree(float first, float second, float third, const MultiOptions& options = {}) noexcept {
    PlayScene scene;
    if (!Must(scene.ready && scene.AddHold(1.0f) && scene.AddHold(10.0f) &&
              scene.AddHold(100.0f))) {
        return -1.0f;
    }

    const AnimationValueRef weights[] = {scene.t.Constant(first), scene.t.Constant(second),
                                         scene.t.Constant(third)};
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)BlendThree(scene, weights, options);
    for (uint32 clip = 0; clip < 3; ++clip) {
        (void)scene.PlayClip(clip);
    }

    if (!Must(scene.Start())) {
        return -1.0f;
    }

    const float result = scene.Slide(0.1);
    CHECK(scene.BuffersAreFree());
    return result;
}

TEST(AnimationGraphMix_ManyPoses) {
    CHECK(Near(MixThree(0.25f, 0.5f, 0.25f), 30.25f, 1.0e-3f));
    // 합으로 나눈다.
    CHECK(Near(MixThree(1.0f, 3.0f, 0.0f), 7.75f, 1.0e-3f));
    CHECK(MixThree(0.0f, 7.0f, 0.0f) == 10.0f);
    // 합이 0이면 참조 pose다.
    CHECK(MixThree(0.0f, 0.0f, 0.0f) == 0.0f);
    CHECK(MixThree(-1.0f, 0.0f, 1.0f) == 0.0f);
}

TEST(AnimationGraphMix_ManyPosesWithoutNormalizing) {
    MultiOptions options;
    options.normalize = false;
    CHECK(Near(MixThree(0.25f, 0.25f, 0.25f, options), 27.75f, 1.0e-3f));
    // 하나하나를 0에서 1로 자른다.
    CHECK(Near(MixThree(9.0f, -4.0f, 0.5f, options), 51.0f, 1.0e-3f));
    options.scale = 0.5f;
    options.bias = 0.25f;
    CHECK(Near(MixThree(0.5f, 0.0f, 0.0f, options), 0.5f + 2.5f + 25.0f, 1.0e-3f));
    // 합에 같은 계산을 한 값이 0이면 참조 pose다.
    options.scale = 1.0f;
    options.bias = 0.0f;
    CHECK(MixThree(1.0f, -1.0f, 0.0f, options) == 0.0f);
}

TEST(AnimationGraphMix_EmptySumIgnoresTheBias) {
    MultiOptions options;
    options.bias = 0.5f;
    // 나눌 합이 없으면 더할 것이 있어도 참조 pose다.
    CHECK(MixThree(0.0f, 0.0f, 0.0f, options) == 0.0f);
}

TEST(AnimationGraphMix_OnePoseWithPartOfTheWeightKeepsItsRotation) {
    PlayScene scene;
    REQUIRE(scene.ready &&
            AddTurn(scene, Vec3(0.0f, 10.0f, 0.0f), Quat(0.0f, 0.0f, 0.70710678f, 0.70710678f)) &&
            scene.AddHold(0.0f));
    const AnimationValueRef half = scene.t.Constant(0.5f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, half);
    (void)scene.t.Pose(AnimationMultiBlendNodeKey, {4, 5}, {half, scene.t.Constant(0.0f)});
    scene.Properties<AnimationMultiBlendProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteBool("normalize", false); });
    (void)scene.PlayClip(1);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start() && scene.Update(0.5) && scene.Evaluate());
    // 클립은 45도를 돌아 있고 반씩 섞으면 22.5도다.
    const Quat rotation = scene.pose.Local()[Child].rotation;
    CHECK(Near(rotation.z, 0.19509032f, PlayTolerance));
    CHECK(Near(rotation.w, 0.98078528f, PlayTolerance));
}

TEST(AnimationGraphMix_ManyPosesAreBlendedLikeTheFunction) {
    PlayScene scene;
    REQUIRE(scene.ready &&
            AddTurn(scene, Vec3(4.0f, 8.0f, 1.0f), Quat(0.0f, 0.0f, 0.70710678f, 0.70710678f)) &&
            AddTurn(scene, Vec3(-2.0f, 3.0f, 0.0f), Quat(0.6f, 0.0f, 0.0f, 0.8f)) &&
            AddTurn(scene, Vec3(1.0f, 1.0f, 1.0f), Quat(0.0f, 1.0f, 0.0f, 0.0f)));
    const float weights[] = {0.5f, 0.25f, 0.25f};
    const AnimationValueRef inputs[] = {scene.t.Constant(0.5f), scene.t.Constant(0.25f),
                                        scene.t.Constant(0.25f)};
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)BlendThree(scene, inputs, {});
    for (uint32 clip = 0; clip < 3; ++clip) {
        (void)scene.PlayClip(clip);
    }

    REQUIRE(scene.Start() && scene.Update(0.5) && scene.Evaluate());
    Array<Transform3f> poses[] = {Array<Transform3f>(scene.Memory()),
                                  Array<Transform3f>(scene.Memory()),
                                  Array<Transform3f>(scene.Memory())};
    Span<const Transform3f> views[3];
    for (uint32 clip = 0; clip < 3; ++clip) {
        scene.EvaluateClip(clip, 0.5, poses[clip]);
        views[clip] = poses[clip].View();
    }

    Array<Transform3f> expected(scene.Memory());
    REQUIRE(expected.TryResize(PlayBoneCount));
    BlendPoses(views, weights, scene.clips.required.Evaluate(), expected.View());
    CHECK(scene.SameNormalized(expected));
}

// 가중을 x로 읽는 장면이다: 자세 0과 1을 섞는다.
struct WeightScene : PlayScene {
    template <typename Write>
    WeightScene(AnimationValueRef (*input)(PlayScene&), Write write) noexcept {
        REQUIRE(ready && AddHold(0.0f) && AddHold(1.0f) && clips.AddCurve(0, "Lead", 0.5f, 0.5f));
        value = input(*this);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)BlendBy(2, 3, {value}, write);
        (void)PlayClip(0);
        (void)PlayClip(1);
        started = Start();
        CHECK(started);
    }

    float Weight(double seconds, Slot input) noexcept {
        Set(value, input);
        return Slide(seconds);
    }

    float Weight(double seconds, float input) noexcept {
        return Weight(seconds, Slot::FromFloat(input));
    }

    AnimationValueRef value;
    bool started = false;
};

AnimationValueRef FloatWeight(PlayScene& scene) noexcept {
    return scene.Float("Weight", 0.0f);
}

AnimationValueRef BoolWeight(PlayScene& scene) noexcept {
    return scene.Param("Weight", AnimationValueType::Bool, Slot::FromBool(false));
}

TEST(AnimationGraphMix_WeightIsMappedScaledAndClamped) {
    WeightScene scene(&FloatWeight, [](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("mapRange", true) && writer.WriteFloat("inMin", 10.0f) &&
               writer.WriteFloat("inMax", 30.0f) && writer.WriteFloat("outMin", 0.0f) &&
               writer.WriteFloat("outMax", 2.0f) && writer.WriteFloat("scale", 0.5f) &&
               writer.WriteFloat("bias", 0.125f) && writer.WriteBool("clamp", true) &&
               writer.WriteFloat("clampMin", 0.25f) && writer.WriteFloat("clampMax", 0.75f);
    });
    REQUIRE(scene.started);
    // (20 − 10) / 20 × 2 × 0.5 + 0.125이다.
    CHECK(Near(scene.Weight(0.1, 20.0f), 0.625f, PlayTolerance));
    CHECK(Near(scene.Weight(0.1, 15.0f), 0.375f, PlayTolerance));
    CHECK(Near(scene.Weight(0.1, -100.0f), 0.25f, PlayTolerance));
    CHECK(Near(scene.Weight(0.1, 100.0f), 0.75f, PlayTolerance));
}

TEST(AnimationGraphMix_EmptyRangeIsAStep) {
    WeightScene scene(&FloatWeight, [](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("mapRange", true) && writer.WriteFloat("inMin", 2.0f) &&
               writer.WriteFloat("inMax", 2.0f);
    });
    REQUIRE(scene.started);
    CHECK(scene.Weight(0.1, 1.9f) == 0.0f);
    CHECK(scene.Weight(0.1, 2.0f) == 1.0f);
}

TEST(AnimationGraphMix_WeightFollowsSmoothly) {
    WeightScene scene(&FloatWeight, [](NodePropertyWriter& writer) noexcept {
        return writer.WriteBool("smooth", true) && writer.WriteFloat("increaseSpeed", 5.0f) &&
               writer.WriteFloat("decreaseSpeed", 2.5f);
    });
    REQUIRE(scene.started);
    // 처음 갱신은 바로 목표다.
    CHECK(Near(scene.Weight(0.1, 0.25f), 0.25f, PlayTolerance));
    // 남은 거리의 0.1 × 5만큼 간다.
    CHECK(Near(scene.Weight(0.1, 0.75f), 0.5f, PlayTolerance));
    CHECK(Near(scene.Weight(0.1, 0.0f), 0.375f, PlayTolerance));
    scene.graph->Reset();
    CHECK(Near(scene.Weight(0.1, 1.0f), 1.0f, PlayTolerance));
}

TEST(AnimationGraphMix_WeightSwitchesOverTime) {
    WeightScene scene(&BoolWeight, [](NodePropertyWriter& writer) noexcept {
        return writer.WriteEnum("source", AnimationWeightSource::Bool) &&
               writer.WriteFloat("blendInDuration", 1.0f) &&
               writer.WriteFloat("blendOutDuration", 0.5f) &&
               writer.WriteEnum("easing", BlendEasing::Linear);
    });
    REQUIRE(scene.started);
    const Slot on = Slot::FromBool(true);
    const Slot off = Slot::FromBool(false);
    CHECK(scene.Weight(0.25, off) == 0.0f);
    CHECK(Near(scene.Weight(0.25, on), 0.25f, PlayTolerance));
    CHECK(Near(scene.Weight(0.25, on), 0.5f, PlayTolerance));
    // 0.5에서 0까지 0.5초가 걸린다.
    CHECK(Near(scene.Weight(0.25, off), 0.25f, PlayTolerance));
    CHECK(scene.Weight(0.25, off) == 0.0f);
    // 처음 갱신은 바로 목표다.
    scene.graph->Reset();
    CHECK(scene.Weight(0.0, on) == 1.0f);
}

TEST(AnimationGraphMix_WeightReadsTheLastPose) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(1.0f) &&
            scene.clips.AddCurve(0, "Lead", 0.5f, 0.5f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.BlendBy(2, 3, {}, [](NodePropertyWriter& writer) noexcept {
        return writer.WriteEnum("source", AnimationWeightSource::Curve) &&
               writer.WriteText("curveName", "Lead");
    });
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    // 아직 평가한 것이 없다.
    CHECK(scene.Slide(0.1) == 0.0f);
    CHECK(Near(scene.Slide(0.1), 0.5f, PlayTolerance));
    // 섞인 뒤의 커브가 0.25다. 평가하지 않은 갱신은 바꾸지 않는다.
    REQUIRE(scene.Update(0.1));
    CHECK(Near(scene.Slide(0.1), 0.25f, PlayTolerance));
}

TEST(AnimationGraphMix_InvalidWeightIsZeroAndReported) {
    WeightScene scene(&FloatWeight, [](NodePropertyWriter& writer) noexcept {
        return writer.WriteFloat("scale", 3.0e38f);
    });
    REQUIRE(scene.started);
    CHECK(scene.Weight(0.1, 0.0f) == 0.0f && !scene.graph->TakeInvalidValue());
    CHECK(scene.Weight(0.1, 1.0e30f) == 0.0f);
    CHECK(scene.graph->TakeInvalidValue());
    CHECK(!scene.graph->TakeInvalidValue());
}

} // namespace animation_graph_mix_tests
