#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.h>
#include <AnimationRuntime/PoseAdditive.h>

// 가산을 만들고 더하기다(Docs/Design/AnimationGraph 14.8절).
namespace animation_graph_additive_tests {

using namespace animation_graph_play_test;

// 출력 <- 더하기(클립 0, 만들기(클립 0, 클립 1))이다. 클립 0에서는 root가, 1에서는 child가 돈다.
struct AdditiveScene : PlayScene {
    explicit AdditiveScene(bool meshSpace) noexcept {
        const FrameRate rate = FrameRate::TryCreate(1, 1).Value();
        REQUIRE(ready &&
                clips.AddClip(rate, Root, Vec3::Zero(), Vec3(1.0f, 2.0f, 3.0f),
                              Quat(0.0f, 0.0f, 0.70710678f, 0.70710678f)) &&
                clips.AddClip(rate, Child, Vec3(0.0f, 10.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f),
                              Quat(0.6f, 0.0f, 0.0f, 0.8f)) &&
                clips.AddCurve(0, "Smile", 1.0f, 1.0f) && clips.AddCurve(1, "Smile", 3.0f, 3.0f));
        weight = Float("Weight", 1.0f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {weight});
        (void)PlayClip(0);
        (void)t.Pose(
            meshSpace ? AnimationMakeMeshAdditiveNodeKey : AnimationMakeAdditiveNodeKey, {4, 5}, {},
            {}, meshSpace ? AnimationPoseSpace::MeshAdditive : AnimationPoseSpace::LocalAdditive);
        (void)PlayClip(0);
        (void)PlayClip(1);
        started = Start();
        CHECK(started);
    }

    // 부른 함수로 만든 pose와 비교한다.
    bool MatchesFunctions(bool meshSpace, float amount) noexcept {
        Array<Transform3f> base(Memory());
        Array<Transform3f> meshBase(Memory());
        Array<Transform3f> additive(Memory());
        EvaluateClip(0, 0.5, base);
        EvaluateClip(0, 0.5, meshBase);
        EvaluateClip(1, 0.5, additive);
        const Span<const uint16> bones = clips.required.Evaluate();
        if (meshSpace) {
            ConvertToMeshRotation(clips.bones, meshBase.View(), bones);
            ConvertToMeshRotation(clips.bones, additive.View(), bones);
        }

        ConvertToAdditive(additive.View(), meshBase.View(), bones);
        AccumulateAdditive(clips.bones, base.View(), additive.View(), amount,
                           meshSpace ? AdditiveType::MeshSpaceRotation : AdditiveType::LocalSpace,
                           bones);
        return SameNormalized(base);
    }

    AnimationValueRef weight;
    bool started = false;
};

TEST(AnimationGraphAdditive_MakeAndApplyLikeTheFunctions) {
    for (const bool meshSpace : {false, true}) {
        AdditiveScene scene(meshSpace);
        REQUIRE(scene.started && scene.Update(0.5) && scene.Evaluate());
        CHECK(scene.MatchesFunctions(meshSpace, 1.0f));
        CHECK(Near(scene.poseCurves.Get(scene.N("Smile")), 3.0f, PlayTolerance));
        // 차이를 모두 더하면 클립 1의 자세가 된다.
        Array<Transform3f> target(scene.Memory());
        scene.EvaluateClip(1, 0.5, target);
        for (const uint16 bone : scene.clips.required.Evaluate()) {
            const Vec3 difference = scene.pose.Local()[bone].translation - target[bone].translation;
            CHECK(Near(difference.x, 0.0f, PlayTolerance) &&
                  Near(difference.y, 0.0f, PlayTolerance) &&
                  Near(difference.z, 0.0f, PlayTolerance));
        }

        scene.graph->Reset();
        scene.Set(scene.weight, 0.25f);
        REQUIRE(scene.Update(0.5) && scene.Evaluate());
        CHECK(scene.MatchesFunctions(meshSpace, 0.25f));
        CHECK(Near(scene.poseCurves.Get(scene.N("Smile")), 1.5f, PlayTolerance));
        CHECK(scene.BuffersAreFree());
    }
}

TEST(AnimationGraphAdditive_ZeroWeightIsTheBase) {
    AdditiveScene scene(false);
    REQUIRE(scene.started);
    scene.Set(scene.weight, 0.0f);
    REQUIRE(scene.Update(0.5) && scene.Evaluate());
    Array<Transform3f> base(scene.Memory());
    scene.EvaluateClip(0, 0.5, base);
    CHECK(scene.SameNormalized(base));
    CHECK(scene.graph->Buffers().Count() == 1);
}

// 출력 <- 더하기(클립 0, additive)이다. additive는 노드 3부터 만든다.
template <typename MakeAdditive>
void CheckChangesNothing(MakeAdditive makeAdditive) noexcept {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(3.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {scene.t.Constant(1.0f)});
    (void)scene.PlayClip(0);
    makeAdditive(scene);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.1), 3.0f, PlayTolerance));
    CHECK(Near(scene.X(Root), 0.0f, PlayTolerance) && Near(scene.X(Tip), 0.0f, PlayTolerance));
    for (const uint16 bone : scene.clips.required.Evaluate()) {
        CHECK(Near(scene.pose.Local()[bone].scale.x, 1.0f, PlayTolerance));
    }
}

void AddIdentity(PlayScene& scene, AnimationPoseSpace space) noexcept {
    (void)scene.t.Pose(AnimationAdditiveIdentityNodeKey, {}, {}, {}, space);
}

TEST(AnimationGraphAdditive_IdentityChangesNothing) {
    for (const AnimationPoseSpace space :
         {AnimationPoseSpace::LocalAdditive, AnimationPoseSpace::MeshAdditive}) {
        CheckChangesNothing([=](PlayScene& scene) noexcept { AddIdentity(scene, space); });
        // 쓸 입력이 하나도 없는 여럿 섞기다.
        CheckChangesNothing([=](PlayScene& scene) noexcept {
            const AnimationValueRef none = scene.t.Constant(0.0f);
            (void)scene.t.Pose(AnimationMultiBlendNodeKey, {4, 5}, {none, none}, {}, space);
            AddIdentity(scene, space);
            AddIdentity(scene, space);
        });
    }
}

TEST(AnimationGraphAdditive_AdditiveClip) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(3.0f) && scene.AddHold(5.0f));
    // 참조 pose와의 차이인 클립이다.
    scene.clips.Clip(1).additiveType = AdditiveType::LocalSpace;
    scene.clips.Clip(1).additiveBasePose = AdditiveBasePose::RefPose;
    PlayOptions options;
    options.space = AnimationPoseSpace::LocalAdditive;
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {weight});
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1, options);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.1), 8.0f, PlayTolerance));
    scene.Set(weight, 0.5f);
    CHECK(Near(scene.Slide(0.1), 5.5f, PlayTolerance));
}

} // namespace animation_graph_additive_tests
