#include "BlendPlayerTestSupport.h"

#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <AnimationRuntime/ClipEventStateTracker.h>
#include <AnimationRuntime/RootMotion.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB4 시험이다(Docs/Design/AnimationBlend 6.3–6.5, 8.2절): 클립마다 다른 설정(보간, root motion,
// 가산 기준)이 표본의 평가에 그대로 쓰이는지, 구간 이벤트가 표본 사이를 넘어가는지.
namespace rocks::test {
namespace blend_clip_setting_tests_file {

using namespace blend_player_fixture;

constexpr float Tolerance = 1.0e-4f;

bool SameTransform(const Transform3f& a, const Transform3f& b) noexcept {
    return a.rotation == b.rotation && a.translation == b.translation && a.scale == b.scale;
}

struct SettingScene : BlendPlayerScene {
    SettingScene() noexcept : out(allocator) {
    }

    bool Begin() noexcept {
        return Start() && out.TryResize(bones.BoneCount());
    }

    void Evaluate() noexcept {
        EvaluateAnimationBlend(bones, required, data, bindings.View(), player, false, out.View(),
                               scratch);
    }

    // 클립 하나의 설정을 모두 넣어 바로 뽑은 root motion이다.
    Transform3f ClipRootMotion(uint32 sample, bool useAdditive) const noexcept {
        const uint32 index = data.samples[sample].clip;
        const AnimationClipData& clip = *data.clips[index].data;
        ClipPoseContext context;
        context.interpolation = clip.interpolation;
        context.rootMotion = clip.rootMotion;
        const AdditiveClipInput input =
            useAdditive
                ? SharedAnimationClipAdditiveInput(data.clips.View(), bindings.View(), index)
                : AdditiveClipInput{};
        return ExtractRootMotion(bindings[index], clip.playback, context, Of(sample).travel,
                                 useAdditive ? &input : nullptr);
    }

    Array<Transform3f> out;
};

// Step 보간: 자세와 root motion이 앞 키에 머문다.
TEST(BlendClipSettings_StepInterpolation) {
    SettingScene scene;
    REQUIRE(scene.AddMover(1, 1, 8.0f) && scene.AddSample(0));
    scene.Clip(0).interpolation = ClipInterpolation::Step;
    REQUIRE(scene.Begin());
    scene.Advance(0.0, 0.5);
    scene.Evaluate();
    CHECK(Near(scene.out[Root].translation.x, 0.0f, Tolerance));
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x, 0.0f, Tolerance));
    scene.Clip(0).interpolation = ClipInterpolation::Linear;
    scene.Evaluate();
    CHECK(Near(scene.out[Root].translation.x, 4.0f, Tolerance) &&
          Near(scene.RootMotion()->translation.x, 4.0f, Tolerance));
}

// root의 크기를 쓰는 root motion 설정이 표본마다 전해진다.
TEST(BlendClipSettings_RootMotionScale) {
    SettingScene scene;
    REQUIRE(scene.AddMover(1, 1, 8.0f) && scene.AddSample(0));
    for (Vec3& scale : scene.Clip(0).playback.tracks[0].scale) {
        scale = Vec3(2.0f, 2.0f, 2.0f);
    }

    REQUIRE(scene.Begin());
    scene.Advance(0.0, 0.5);
    REQUIRE(scene.RootMotion());
    const float normalized = scene.RootMotion()->translation.x;
    CHECK(SameTransform(*scene.RootMotion(), scene.ClipRootMotion(0, false)));
    scene.Clip(0).rootMotion.useNormalizedScale = false;
    CHECK(SameTransform(*scene.RootMotion(), scene.ClipRootMotion(0, false)));
    CHECK(math::Abs(scene.RootMotion()->translation.x - normalized) > 0.5f);
}

// 가산 클립의 root motion은 기준 클립과의 차이다.
TEST(BlendClipSettings_AdditiveRootMotion) {
    SettingScene scene;
    REQUIRE(scene.AddMover(1, 1, 8.0f) && scene.AddMover(1, 1, 6.0f) && scene.AddSample(0));
    scene.data.additiveType = AdditiveType::LocalSpace;
    scene.data.clips[0].baseClip = 1;
    scene.Clip(0).additiveType = AdditiveType::LocalSpace;
    scene.Clip(0).additiveBasePose = AdditiveBasePose::Scaled;
    REQUIRE(scene.Begin());
    scene.Advance(0.0, 0.5);
    REQUIRE(scene.RootMotion());
    CHECK(SameTransform(*scene.RootMotion(), scene.ClipRootMotion(0, true)));
    CHECK(Near(scene.RootMotion()->translation.x, 1.0f, Tolerance));
}

// 표본마다 자기 기준 클립을 쓴다. 기준 클립에만 있는 커브의 자리도 미리 잡는다.
TEST(BlendClipSettings_AdditiveBases) {
    SettingScene scene;
    const FrameRate second = FrameRate::TryCreate(1, 1).Value();
    const Vec3 rest(0.0f, 10.0f, 0.0f);
    REQUIRE(scene.AddClip(second, Child, rest, Vec3(4.0f, 10.0f, 0.0f)) &&
            scene.AddClip(second, Child, rest, Vec3(0.0f, 30.0f, 0.0f)) &&
            scene.AddClip(second, Child, rest, Vec3(1.0f, 10.0f, 0.0f)) &&
            scene.AddClip(second, Child, rest, Vec3(0.0f, 14.0f, 0.0f)) && scene.AddSample(0) &&
            scene.AddSample(1));
    scene.data.additiveType = AdditiveType::LocalSpace;
    for (const uint32 clip : {0u, 1u}) {
        scene.data.clips[clip].baseClip = clip + 2;
        scene.Clip(clip).additiveType = AdditiveType::LocalSpace;
        scene.Clip(clip).additiveBasePose = AdditiveBasePose::Scaled;
    }

    REQUIRE(scene.AddCurve(0, "A", 1.0f, 1.0f) && scene.AddCurve(2, "B", 2.0f, 2.0f) &&
            scene.AddCurve(2, "C", 4.0f, 4.0f) && scene.Begin());
    CurveSet curves(scene.allocator);
    scene.failing.FailFromAttempt(1);
    scene.Advance(0.5, 0.5);
    scene.Evaluate();
    // 0.5초: 첫째 차이는 (2 − 0.5, 0), 둘째는 (0, 10 − 2)다.
    CHECK(Near(scene.out[Child].translation.x, 0.75f, Tolerance) &&
          Near(scene.out[Child].translation.y, 4.0f, Tolerance));
    REQUIRE(EvaluateAnimationBlendCurves(scene.data, scene.bindings.View(), scene.player, curves,
                                         scene.scratch));
    CHECK(scene.failing.Attempts() == 0);
    CHECK(Near(curves.Get(scene.N("A")), 0.5f, Tolerance) &&
          Near(curves.Get(scene.N("B")), -1.0f, Tolerance) &&
          Near(curves.Get(scene.N("C")), -2.0f, Tolerance));
}

// 가장 큰 표본이 다른 클립으로 바뀌면 앞 클립의 구간 이벤트가 끝나고 새 클립의 것이 시작한다.
// 같은 클립의 다른 표본으로 바뀌면 이어진다.
TEST(BlendClipSettings_StateEventsFollowHighest) {
    SettingScene scene;
    REQUIRE(scene.AddStill(1, 4) && scene.AddStill(1, 4) && scene.AddEvent(0, 0.5f, 3.0f) &&
            scene.AddEvent(1, 0.5f, 3.0f) && scene.AddSample(0) && scene.AddSample(1) &&
            scene.AddSample(1) && scene.Begin());
    ClipEventStateTracker tracker(scene.allocator);
    ClipEventDispatch dispatch(scene.allocator);
    Array<AnimationBlendEventHit> hits(scene.allocator);
    Array<QueuedClipEvent> queue(scene.allocator);
    RandomStream random(1);
    const auto step = [&](double input) noexcept {
        hits.Clear();
        queue.Clear();
        dispatch.Clear();
        scene.Advance(input, 0.5);
        return ExtractAnimationBlendEvents(scene.data, scene.player.Samples(), hits) &&
               QueueAnimationBlendEvents(scene.data, hits.View(), ClipEventFilterContext{}, random,
                                         queue) &&
               tracker.Update(queue.View(), dispatch);
    };
    REQUIRE(step(0.0) && step(0.25));
    CHECK(tracker.Active().Size() == 1 && dispatch.ended.IsEmpty());
    REQUIRE(step(0.75));
    REQUIRE(dispatch.ended.Size() == 1 && dispatch.began.Size() == 1);
    CHECK(dispatch.ended[0].event.source == scene.data.clips[0].data.Get() &&
          dispatch.began[0].event.source == scene.data.clips[1].data.Get());
    REQUIRE(step(2.0));
    CHECK(dispatch.ended.IsEmpty() && dispatch.began.IsEmpty() && dispatch.ticked.Size() == 1);
}

} // namespace blend_clip_setting_tests_file
} // namespace rocks::test
