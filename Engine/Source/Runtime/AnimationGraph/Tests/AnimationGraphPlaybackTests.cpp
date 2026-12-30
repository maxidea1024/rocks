#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.h>
#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <Base/InitializerList.h>

// 클립과 블렌드의 재생과 표본이다(Docs/Design/AnimationGraph 14.6·14.8절).
namespace animation_graph_playback_tests {

using namespace animation_graph_play_test;

Quat QuarterTurn() noexcept {
    return Quat(0.0f, 0.0f, 0.70710678f, 0.70710678f);
}

TEST(AnimationGraphPlayback_ClipIsTheSameAsTheClipItself) {
    PlayScene scene;
    REQUIRE(scene.ready &&
            scene.clips.AddClip(FrameRate::TryCreate(1, 1).Value(), Child, Vec3(0.0f, 10.0f, 0.0f),
                                Vec3(4.0f, 8.0f, 1.0f), QuarterTurn()) &&
            scene.clips.AddCurve(0, "Smile", 0.0f, 2.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(scene.binding->Warnings().IsEmpty());
    double seconds = 0.0;
    for (const double delta : {0.0, 0.25, 0.125, 0.5}) {
        REQUIRE(scene.Update(delta) && scene.Evaluate());
        seconds += delta;
        Array<Transform3f> expected(scene.Memory());
        scene.EvaluateClip(0, seconds, expected);
        CHECK(scene.SameNormalized(expected));
        CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")),
                   static_cast<float>(seconds) * 2.0f, PlayTolerance));
    }

    CHECK(scene.BuffersAreFree());
}

TEST(AnimationGraphPlayback_StartRateAndLoop) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f));
    const AnimationValueRef rate = scene.Float("Rate", 1.0f);
    const AnimationValueRef start = scene.Float("Start", 0.5f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0, rate, start, {});
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.25), 7.5f, PlayTolerance));
    // 시작 위치는 재생을 시작할 때만 읽는다.
    scene.Set(start, 0.0f);
    CHECK(Near(scene.Slide(0.5), 2.5f, PlayTolerance));
    scene.Set(rate, -2.0f);
    CHECK(Near(scene.Slide(0.25), 7.5f, PlayTolerance));
    scene.Set(rate, 0.0f);
    CHECK(Near(scene.Slide(1.0), 7.5f, PlayTolerance));

    // 되돌리면 음수 배율은 끝에서 시작한다.
    scene.Set(rate, -1.0f);
    scene.graph->Reset();
    CHECK(Near(scene.Slide(0.25), 7.5f, PlayTolerance));
}

TEST(AnimationGraphPlayback_NeedsTheSameSkeleton) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0);
    scene.meshSkeleton = AssetId{ClipGuid(0)};
    const auto bound = scene.Bind(scene.Memory());
    CHECK(!bound && bound.Error() == ErrorCode::InvalidArgument);
}

TEST(AnimationGraphPlayback_StopsAtTheEndWithoutLoop) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f));
    PlayOptions options;
    options.loop = false;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0, options);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.75), 7.5f, PlayTolerance));
    CHECK(Near(scene.Slide(0.75), 10.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.75), 10.0f, PlayTolerance));
}

TEST(AnimationGraphPlayback_ReferenceBeforeTheFirstUpdate) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(5.0f) && scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    REQUIRE(scene.poseChannels.curves.TrySet(scene.N("Old"), 1.0f));
    REQUIRE(scene.Evaluate());
    CHECK(scene.X() == 0.0f && scene.poseChannels.curves.Size() == 0);
    CHECK(scene.Slide(0.0) == 5.0f && scene.poseChannels.curves.Size() == 1);
    // 되돌리면 다시 갱신할 때까지 참조 pose다.
    scene.graph->Reset();
    REQUIRE(scene.Evaluate());
    CHECK(scene.X() == 0.0f && scene.poseChannels.curves.Size() == 0);
}

uint32 PlayBlend(PlayScene& scene, AnimationValueRef x, AnimationValueRef rate,
                 bool resetOnRelevant) noexcept {
    const AnimationValueRef zero = scene.t.Constant(0.0f);
    const uint32 node = scene.t.Pose(AnimationBlendNodeKey, {}, {x, zero, rate, zero});
    scene.Properties<AnimationBlendNodeProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("blend", BlendGuid) &&
               writer.WriteBool("resetOnRelevant", resetOnRelevant);
    });
    return node;
}

uint32 PlayBlend(PlayScene& scene, AnimationValueRef x) noexcept {
    return PlayBlend(scene, x, scene.t.Constant(1.0f), false);
}

TEST(AnimationGraphPlayback_BlendWithNegativeRateStartsAtTheEnd) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.clips.AddSample(0) &&
            scene.clips.AddSample(0));
    const AnimationValueRef rate = scene.Float("Rate", -1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)PlayBlend(scene, scene.t.Constant(0.0f), rate, false);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.25), 7.5f, PlayTolerance));
    CHECK(Near(scene.Slide(0.25), 5.0f, PlayTolerance));
    // 시작 위치는 재생을 시작할 때만 정한다.
    scene.Set(rate, 1.0f);
    CHECK(Near(scene.Slide(0.25), 7.5f, PlayTolerance));
}

// B로 섞이는 블렌드를 0.25 재생하고 숨겼다가 다시 0.125 재생한 시간이다.
float BlendTimeAfterHiding(bool resetOnRelevant) noexcept {
    PlayScene scene;
    if (!Must(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.clips.AddSample(0) &&
              scene.clips.AddSample(0))) {
        return -1.0f;
    }

    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    (void)PlayBlend(scene, scene.t.Constant(0.0f), scene.t.Constant(1.0f), resetOnRelevant);
    if (!Must(scene.Start())) {
        return -1.0f;
    }

    CHECK(Near(scene.Slide(0.25), 2.0f, PlayTolerance));
    scene.Set(weight, 0.0f);
    CHECK(scene.Slide(0.25) == 0.0f);
    scene.Set(weight, 1.0f);
    return scene.Slide(0.125) / 8.0f;
}

TEST(AnimationGraphPlayback_BlendResetsWhenRelevantAgain) {
    CHECK(Near(BlendTimeAfterHiding(false), 0.375f, PlayTolerance));
    CHECK(Near(BlendTimeAfterHiding(true), 0.125f, PlayTolerance));
}

TEST(AnimationGraphPlayback_BlendIsTheSameAsTheBlendItself) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.AddSlide(20.0f, 40.0f) &&
            scene.clips.AddSample(0) && scene.clips.AddSample(1));
    const AnimationValueRef x = scene.Float("X", 0.25f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)PlayBlend(scene, x);
    REQUIRE(scene.Start());
    Array<Transform3f> expected(scene.Memory());
    REQUIRE(expected.TryResize(PlayBoneCount));
    for (const float input : {0.25f, 0.25f, 0.75f, 1.0f}) {
        scene.Set(x, input);
        REQUIRE(scene.Update(0.125) && scene.Evaluate());
        scene.clips.Advance(input, 0.125);
        EvaluateAnimationBlend(scene.clips.bones, scene.clips.required, scene.clips.data,
                               scene.clips.bindings.View(), scene.clips.player, false,
                               expected.View(), scene.clips.scratch);
        CHECK(scene.SameNormalized(expected));
    }
}

uint32 SampleClip(PlayScene& scene, AnimationValueRef time, bool advance,
                  bool loop = true) noexcept {
    const uint32 node = scene.t.Pose(AnimationClipSampleNodeKey, {}, {time});
    scene.Properties<AnimationClipSampleProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("clip", ClipGuid(0)) && writer.WriteBool("advance", advance) &&
               writer.WriteBool("loop", loop);
    });
    return node;
}

TEST(AnimationGraphPlayback_SampleJumpsToTheTime) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.clips.AddEvent(0, 0.5f));
    const AnimationValueRef time = scene.Float("Time", 0.25f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)SampleClip(scene, time, false);
    REQUIRE(scene.Start());
    CHECK(scene.UpdateEvents(0.1) == 0);
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.X(), 2.5f, PlayTolerance));
    // 지나간 것이 아니므로 사이의 이벤트가 없다.
    scene.Set(time, 0.75f);
    CHECK(scene.UpdateEvents(0.1) == 0);
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.X(), 7.5f, PlayTolerance));
    // 길이로 자른다.
    scene.Set(time, 9.0f);
    CHECK(Near(scene.Slide(0.1), 10.0f, PlayTolerance));
    scene.Set(time, -1.0f);
    CHECK(Near(scene.Slide(0.1), 0.0f, PlayTolerance));
}

TEST(AnimationGraphPlayback_SampleAdvancesThroughEvents) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.clips.AddEvent(0, 0.5f) &&
            scene.clips.AddEvent(0, 0.05f));
    const AnimationValueRef time = scene.Float("Time", 0.75f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)SampleClip(scene, time, true);
    REQUIRE(scene.Start());
    // 첫 갱신은 지나간 것이 없다.
    CHECK(scene.UpdateEvents(0.1) == 0);
    // 가까운 쪽은 끝을 넘어 처음으로 가는 길이다.
    scene.Set(time, 0.1f);
    CHECK(scene.UpdateEvents(0.1) == 1);
    scene.Set(time, 0.45f);
    CHECK(scene.UpdateEvents(0.1) == 0);
    // 흐른 시간이 없어도 옮긴 만큼 지나간다.
    scene.Set(time, 0.6f);
    CHECK(scene.UpdateEvents(0.0) == 1);
    CHECK(scene.UpdateEvents(0.0) == 0);
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.X(), 6.0f, PlayTolerance));
}

uint32 SampleBlend(PlayScene& scene, AnimationValueRef x, AnimationValueRef position,
                   bool advance = false) noexcept {
    const uint32 node =
        scene.t.Pose(AnimationBlendSampleNodeKey, {}, {x, scene.t.Constant(0.0f), position});
    scene.Properties<AnimationBlendSampleProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("blend", BlendGuid) && writer.WriteBool("advance", advance);
    });
    return node;
}

TEST(AnimationGraphPlayback_SampledBlendAdvancesThroughEvents) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.clips.AddEvent(0, 0.5f) &&
            scene.clips.AddEvent(0, 0.05f) && scene.clips.AddSample(0) && scene.clips.AddSample(0));
    const AnimationValueRef position = scene.Float("Position", 0.75f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)SampleBlend(scene, scene.t.Constant(0.0f), position, true);
    REQUIRE(scene.Start());
    // 첫 갱신은 지나간 것이 없다.
    CHECK(scene.UpdateEvents(0.1) == 0);
    // 가까운 쪽은 끝을 넘어 처음으로 가는 길이다.
    scene.Set(position, 0.1f);
    CHECK(scene.UpdateEvents(0.1) == 1);
    scene.Set(position, 0.45f);
    CHECK(scene.UpdateEvents(0.1) == 0);
    scene.Set(position, 0.6f);
    CHECK(scene.UpdateEvents(0.0) == 1);
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.X(), 6.0f, PlayTolerance));
}

TEST(AnimationGraphPlayback_SampledBlendStandsAtThePosition) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.AddSlide(20.0f, 40.0f) &&
            scene.clips.AddSample(0) && scene.clips.AddSample(1));
    const AnimationValueRef x = scene.Float("X", 0.5f);
    const AnimationValueRef position = scene.Float("Position", 0.5f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)SampleBlend(scene, x, position);
    REQUIRE(scene.Start());
    // 5와 30의 가운데다.
    CHECK(Near(scene.Slide(0.3), 17.5f, PlayTolerance));
    // 흐른 시간과 상관없다.
    CHECK(Near(scene.Slide(0.3), 17.5f, PlayTolerance));
    scene.Set(position, 0.0f);
    scene.Set(x, 1.0f);
    CHECK(Near(scene.Slide(0.3), 20.0f, PlayTolerance));
}

TEST(AnimationGraphPlayback_SampleComesBackWithoutPassing) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.clips.AddEvent(0, 0.5f));
    const AnimationValueRef time = scene.Float("Time", 0.4f);
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    (void)SampleClip(scene, time, true, false);
    REQUIRE(scene.Start());
    CHECK(scene.UpdateEvents(0.1) == 0);
    scene.Set(weight, 0.0f);
    CHECK(scene.UpdateEvents(0.1) == 0);
    // 숨은 동안 옮긴 것은 지나간 것이 아니다.
    scene.Set(weight, 1.0f);
    scene.Set(time, 0.6f);
    CHECK(scene.UpdateEvents(0.1) == 0);
    scene.Set(time, 0.45f);
    CHECK(scene.UpdateEvents(0.1) == 1);
}

TEST(AnimationGraphPlayback_SampledBlendAlignsTheMarkers) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) && scene.AddSlide(0.0f, 40.0f) &&
            scene.clips.AddMarker(0, "L", 0.0f) && scene.clips.AddMarker(0, "R", 0.5f) &&
            scene.clips.AddMarker(1, "L", 0.0f) && scene.clips.AddMarker(1, "R", 0.25f) &&
            scene.clips.AddSample(0) && scene.clips.AddSample(1));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)SampleBlend(scene, scene.t.Constant(0.25f), scene.t.Constant(0.25f));
    REQUIRE(scene.Start());
    // 이끄는 표본이 0.25, 따르는 표본이 같은 마커 사이의 절반인 0.125다.
    CHECK(Near(scene.Slide(0.1), 0.75f * 2.5f + 0.25f * 5.0f, PlayTolerance));
}

TEST(AnimationGraphPlayback_EvaluatingTwiceGivesTheSamePose) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 10.0f) &&
            scene.clips.AddCurve(0, "Smile", 0.0f, 1.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    REQUIRE(scene.Update(0.5) && scene.Evaluate());
    const float first = scene.X();
    const uint32 buffers = scene.graph->Buffers().Count();
    REQUIRE(scene.Evaluate());
    CHECK(scene.X() == first &&
          Near(scene.poseChannels.curves.Get(scene.N("Smile")), 0.5f, PlayTolerance));
    CHECK(scene.graph->Buffers().Count() == buffers && scene.BuffersAreFree());
}

} // namespace animation_graph_playback_tests
