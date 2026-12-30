#include "AnimationGraphCallTestScene.h"
#include "AnimationGraphSlotTestScene.h"

#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <Base/InitializerList.h>

// AR7c 시험이다(Docs/Design/AnimationRuntime 10.4절): 그래프가 속성을 나르기. 노드마다의 가중은
// 모든 그래프 시험이 PlayScene::Evaluate에서 본다.
namespace animation_graph_attribute_tests {

using namespace animation_graph_play_test;

using Type = AnimationAttributeType;

// 출력 <- 슬롯 <- 섞기(클립 0, 블렌드 스페이스(클립 0, 1))이다. 클립마다 child의 정수 속성 Step과
// 커브 Smile이 있다.
struct StepScene : SlotScene {
    StepScene() noexcept {
        REQUIRE(ready && AddHold(1.0f) && AddHold(5.0f) && AddStep(0, 10) && AddStep(1, 20) &&
                clips.AddCurve(0, "Smile", 1.0f, 1.0f) && clips.AddCurve(1, "Smile", 1.0f, 1.0f) &&
                clips.AddSample(0) && clips.AddSample(1));
        weight = Float("Weight", 0.25f);
        const AnimationValueRef zero = t.Constant(0.0f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)AddSlot(2);
        (void)Blend(3, 4, weight);
        (void)PlayClip(0);
        (void)t.Pose(AnimationBlendNodeKey, {}, {t.Constant(1.0f), zero, t.Constant(1.0f), zero});
        Properties<AnimationBlendNodeProperties>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("blend", BlendGuid).IsOk();
        });
        started = Start();
        CHECK(started);
    }

    bool AddStep(usize clip, int32 value) noexcept {
        // 먼저 넣으면 AddFollow가 이 클립을 건너뛰므로 함께 넣는다.
        ClipPlaybackAttribute attribute(Memory());
        attribute.bone = N("child");
        attribute.name = N("Step");
        attribute.type = Type::Int;
        return AddFollow() && attribute.times.TryPushBack(0.0f) &&
               attribute.integers.TryPushBack(value) &&
               clips.Clip(clip).playback.attributes.TryPushBack(Move(attribute));
    }

    bool EvaluateWith(const AnimationGraphEvaluation& options) noexcept {
        return graph->Evaluate(clips.required, pose, poseChannels, options) && FollowsPose();
    }

    // 없으면 -1이다.
    int32 Step() noexcept {
        const AnimationAttributeValue* value =
            poseChannels.attributes.Find({Child, N("Step"), Type::Int});
        return value != nullptr ? value->Get<int32>() : -1;
    }

    AnimationValueRef weight;
    bool started = false;
};

TEST(AnimationGraphAttributes_UseTheModes) {
    StepScene scene;
    REQUIRE(scene.started && scene.Update(scene.SlotStep(0.125)));
    REQUIRE(scene.EvaluateWith({}));
    // 0.75 · 10 + 0.25 · 20 = 12.5
    CHECK(scene.Step() == 13);
    AnimationAttributeBlendModeTable modes(scene.Memory());
    REQUIRE(modes.TrySet(scene.N("Step"), AnimationAttributeBlendMode::Override));
    AnimationGraphEvaluation options;
    options.attributeModes = &modes;
    REQUIRE(scene.EvaluateWith(options));
    CHECK(scene.Step() == 10);
    scene.Set(scene.weight, 0.75f);
    REQUIRE(scene.Update(scene.SlotStep(0.125)) && scene.EvaluateWith(options));
    CHECK(scene.Step() == 20);

    // 슬롯의 재생도 표를 따른다. 0.125초 뒤에는 슬롯이 반이다.
    scene.Set(scene.weight, 1.0f);
    (void)scene.PlayInSlot(0);
    scene.Frame(0.1875);
    REQUIRE(scene.Update(scene.SlotStep(0.1875)) && scene.EvaluateWith(options));
    CHECK(scene.Step() == 10);
    CHECK(scene.BuffersAreFree());
}

// 커브의 평가를 꺼도 속성은 남는다.
TEST(AnimationGraphAttributes_StayWithoutCurves) {
    StepScene scene;
    REQUIRE(scene.started);
    AnimationGraphEvaluation options;
    options.evaluatesCurves = false;
    for (const float weight : {0.0f, 0.25f, 1.0f}) {
        scene.Set(scene.weight, weight);
        REQUIRE(scene.Update(scene.SlotStep(0.125)) && scene.EvaluateWith(options));
        CHECK(scene.poseChannels.curves.Size() == 0 && scene.poseChannels.attributes.Size() == 2);
    }

    (void)scene.PlayInSlot(0);
    scene.Frame(0.125);
    REQUIRE(scene.Update(scene.SlotStep(0.125)) && scene.EvaluateWith(options));
    CHECK(scene.poseChannels.curves.Size() == 0 && scene.poseChannels.attributes.Size() == 2);
    // 다시 켜면 둘 다 있다.
    REQUIRE(scene.EvaluateWith({}));
    CHECK(scene.poseChannels.curves.Size() == 1 && scene.poseChannels.attributes.Size() == 2);
}

// 갱신한 적이 없으면 앞의 것이 남지 않는다.
TEST(AnimationGraphAttributes_NeverUpdatedIsEmpty) {
    StepScene scene;
    REQUIRE(scene.started && scene.poseChannels.attributes.TrySet(Child, scene.N("Old"), 1.0f) &&
            scene.poseChannels.curves.TrySet(scene.N("Old"), 1.0f));
    REQUIRE(scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
    CHECK(scene.poseChannels.attributes.IsEmpty() && scene.poseChannels.curves.Size() == 0);
}

// 입력 pose의 속성은 커브를 꺼도 온다. 평가하지 않는 본의 것은 받지 않는다.
TEST(AnimationGraphAttributes_InputPose) {
    CallScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.InputPose("Pose");
    REQUIRE(scene.Start() && scene.Update(0.125));
    Array<Transform3f> given(scene.Memory());
    PoseChannels channels(scene.Memory());
    REQUIRE(given.TryResize(PlayBoneCount) && channels.curves.TrySet(scene.N("Smile"), 1.0f) &&
            channels.attributes.TrySet(Root, scene.N("Step"), 3) &&
            channels.attributes.TrySet(Tip, scene.N("Step"), 4));
    AnimationGraphEvaluation options;
    options.input.local = given.View();
    options.input.channels = &channels;
    options.evaluatesCurves = false;
    AnimationAttributeSet& out = scene.poseChannels.attributes;
    REQUIRE(scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseChannels, options));
    CHECK(out.Size() == 2 && scene.poseChannels.curves.Size() == 0);

    options.evaluatesCurves = true;
    RequiredBonesInput input;
    const uint16 onlyRoot[] = {Root};
    input.lodRequiredBones = onlyRoot;
    RequiredBones required(scene.Memory());
    REQUIRE(BuildRequiredBones(scene.clips.bones, input, required) &&
            scene.graph->Evaluate(required, scene.pose, scene.poseChannels, options));
    CHECK(out.Size() == 1 && scene.poseChannels.curves.Size() == 1);
    const AnimationAttributeValue* kept = out.Find({Root, scene.N("Step"), Type::Int});
    CHECK(kept != nullptr && kept->Get<int32>() == 3);
}

// 차이를 만들고 바탕에 더하면 한쪽에만 있던 속성까지 돌아온다.
TEST(AnimationGraphAttributes_AdditiveComesBack) {
    for (const bool meshSpace : {false, true}) {
        PlayScene scene;
        REQUIRE(scene.ready && scene.AddHold(1.0f) && scene.AddHold(5.0f) && scene.AddFollow());
        ClipPlaybackAttribute attribute(scene.Memory());
        attribute.bone = scene.N("child");
        attribute.name = scene.N("Only");
        attribute.type = Type::Float;
        REQUIRE(attribute.times.TryPushBack(0.0f) && attribute.numbers.TryPushBack(8.0f) &&
                scene.clips.Clip(1).playback.attributes.TryPushBack(Move(attribute)));
        const AnimationValueRef weight = scene.Float("Weight", 1.0f);
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {weight});
        (void)scene.PlayClip(0);
        (void)scene.t.Pose(
            meshSpace ? AnimationMakeMeshAdditiveNodeKey : AnimationMakeAdditiveNodeKey, {4, 5}, {},
            {}, meshSpace ? AnimationPoseSpace::MeshAdditive : AnimationPoseSpace::LocalAdditive);
        (void)scene.PlayClip(0);
        (void)scene.PlayClip(1);
        REQUIRE(scene.Start());
        for (const float amount : {1.0f, 0.5f, 0.0f}) {
            scene.Set(weight, amount);
            REQUIRE(scene.Update(0.125) && scene.Evaluate());
            const AnimationAttributeValue* only =
                scene.poseChannels.attributes.Find({Child, scene.N("Only"), Type::Float});
            CHECK((only != nullptr) == (amount > 0.0f));
            CHECK(only == nullptr || Near(only->Get<float>(), 8.0f * amount, PlayTolerance));
        }
    }
}

} // namespace animation_graph_attribute_tests
