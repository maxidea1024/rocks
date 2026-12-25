#include "AnimationGraphSlotTestScene.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/Composition/CompositionBlendMode.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>
#include <AnimationRuntime/InertialOffset.h>
#include <AnimationRuntime/PoseInertializer.h>
#include <Core/Math/MathUtility.h>

// 관성 노드, 관성 요청의 길, 고르기와 슬롯의 관성이다(Docs/Design/AnimationGraph 15.8절). 시간은
// 모두 이진 소수다.
namespace animation_graph_inertia_tests {

using namespace animation_graph_play_test;

constexpr double QuarterSecond = 0.25;
// 멈춰 있던 크기 1이 1초에 줄 때 0.25초와 0.5초의 값이다.
constexpr float QuarterLeft = 0.896484375f;
constexpr float HalfLeft = 0.5f;

// 클립 0은 x가 늘 1이고 클립 1은 늘 0이다. 둘 사이를 바꾸면 남은 차이가 그대로 x다.
struct InertiaScene : SlotScene {
    InertiaScene() noexcept {
        REQUIRE(ready && AddHold(1.0f) && AddHold(0.0f) && AddProfile("Fast", 0.5f) &&
                AddProfile("Slow", 2.0f));
        condition = Param("Condition", AnimationValueType::Bool, Slot::FromBool(true));
        (void)t.Pose(AnimationOutputNodeKey, {1});
    }

    // child의 시간만 scale배로 바꾸는 프로필이다.
    bool AddProfile(StringView name, float scale) noexcept {
        BoneBlendProfile profile(Memory());
        profile.name = N(name);
        profile.mode = BoneBlendProfileMode::TimeFactor;
        BoneBlendScale bone;
        bone.boneName = N("child");
        bone.scale = scale;
        return profile.bones.TryPushBack(bone) &&
               clips.skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
    }

    uint32 AddInertialize(uint32 source, StringView profile = {}) noexcept {
        const uint32 node = t.Pose(AnimationInertializeNodeKey, {source});
        Properties<AnimationInertializeNodeProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("boneProfile", profile).IsOk();
        });
        return node;
    }

    // condition이 참이면 a, 거짓이면 b로 바로 바꾸는 고르기다.
    uint32
    AddSwitch(uint32 a, uint32 b, float secondsToA = 1.0f, float secondsToB = 1.0f,
              AnimationSelectTransition transition = AnimationSelectTransition::Inertial) noexcept {
        const uint32 node = t.Pose(AnimationSelectByBoolNodeKey, {a, b},
                                   {condition, t.Constant(secondsToA), t.Constant(secondsToB)});
        const Array<uint8> blend =
            Record<AnimationSelectBlend>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteEnum("transition", transition).IsOk();
            });
        Properties<AnimationSelectByBoolProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer
                .WriteRecord("blend", GeneratedType<AnimationSelectBlend>::Schema(), blend.View())
                .IsOk();
        });
        return node;
    }

    // 다음 번호에 클립 0과 1을 고르는 노드와 두 재생을 더한다.
    void AddSwitchedClips(float secondsToA = 1.0f, float secondsToB = 1.0f) noexcept {
        const uint32 next = static_cast<uint32>(t.tables.poses.Size());
        (void)AddSwitch(next + 1, next + 2, secondsToA, secondsToB);
        (void)PlayClip(0);
        (void)PlayClip(1);
    }

    void Choose(bool value) noexcept {
        Set(condition, Slot::FromBool(value));
    }

    float Switch(bool value, double seconds) noexcept {
        Choose(value);
        return Slide(seconds);
    }

    // 관성으로 시작하는 1초짜리 블렌드의 컴포지션이다.
    Data MakeInertial(uint32 clip, StringView slot = BodySlot) noexcept {
        Data data = MakeComposition(clip, slot);
        data->blendIn.mode = CompositionBlendMode::Inertial;
        data->blendIn.time = 1.0f;
        return data;
    }

    // 컴포지션과 함께 진행하고 성공하면 컴포넌트처럼 재생기의 요청을 비운다.
    float SlideWithSlots(double seconds) noexcept {
        Frame(seconds);
        CHECK(Update(SlotStep(seconds)) && Evaluate());
        player.ClearInertialRequests();
        return X();
    }

    // 컴포넌트가 받을 요청이 하나이고 그 시간이 seconds다.
    bool AsksComponent(float seconds) const noexcept {
        const Span<const AnimationInertialRequest> requests = graph->InertialRequests();
        return requests.Size() == 1 && requests[0].seconds == seconds;
    }

    AnimationValueRef condition;
};

// 출력 <- 관성 <- 고르기다.
struct SwitchScene : InertiaScene {
    explicit SwitchScene(StringView profile = {}, float secondsToA = 1.0f,
                         float secondsToB = 1.0f) noexcept {
        (void)AddInertialize(2, profile);
        AddSwitchedClips(secondsToA, secondsToB);
        started = Start();
        CHECK(started);
    }

    // 두 프레임을 재생해 x가 1인 기록을 만든다.
    void Settle() noexcept {
        CHECK(Switch(true, QuarterSecond) == 1.0f && Slide(QuarterSecond) == 1.0f);
    }

    bool started = false;
};

// --- 관성 노드 ---

// 같은 pose를 PoseInertializer에 바로 준 것과 bit까지 같다.
TEST(AnimationGraphInertia_MatchesTheInertializer) {
    constexpr double Step = 0.0625;
    constexpr uint32 Steps = 24;
    constexpr uint32 SwitchEvery = 5;
    InertiaScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) &&
            scene.clips.AddCurve(1, "Smile", 3.0f, 3.0f) &&
            scene.clips.AddCurve(2, "Smile", 1.0f, 1.0f));
    (void)scene.AddInertialize(2);
    (void)scene.AddSwitch(3, 4, 0.5f, 0.5f);
    (void)scene.PlayClip(2);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());

    PoseInertializer inertializer(scene.Memory());
    PoseInertializerFrame frame;
    frame.bones = &scene.clips.bones;
    frame.required = &scene.clips.required;
    Array<Transform3f> expected(scene.Memory());
    CurveSet curves(scene.Memory());
    bool moving = true;
    double seconds = 0.0;
    for (uint32 step = 0; step < Steps; ++step) {
        const bool switches = step > 0 && step % SwitchEvery == 0;
        moving = moving != switches;
        // 고르지 않은 입력은 멈춘다.
        seconds += moving ? Step : 0.0;
        scene.Choose(moving);
        REQUIRE(scene.Update(Step) && scene.Evaluate());

        scene.EvaluateClip(moving ? 2 : 1, moving ? seconds : 0.0, expected);
        curves.Clear();
        REQUIRE(curves.TrySet(scene.N("Smile"), moving ? 1.0f : 3.0f));
        inertializer.AddTime(static_cast<float>(Step));
        REQUIRE(!switches || inertializer.Request(0.5f, Name()));
        REQUIRE(inertializer.Apply(frame, expected.View(), curves));
        CHECK(scene.SameNormalized(expected));
        CHECK(Near(scene.poseCurves.Get(scene.N("Smile")), curves.Get(scene.N("Smile")),
                   PlayTolerance));
        CHECK(scene.BuffersAreFree());
    }
}

TEST(AnimationGraphInertia_BlendsOutTheDifference) {
    SwitchScene scene;
    REQUIRE(scene.started);
    scene.Settle();
    CHECK(Near(scene.Switch(false, QuarterSecond), QuarterLeft, PlayTolerance));
    CHECK(Near(scene.Slide(QuarterSecond), HalfLeft, PlayTolerance));
    CHECK(Near(scene.Slide(QuarterSecond), 1.0f - QuarterLeft, PlayTolerance));
    CHECK(scene.Slide(QuarterSecond) == 0.0f);
    // 이 노드가 받았으므로 컴포넌트에는 묻지 않는다.
    CHECK(scene.graph->InertialRequests().IsEmpty() && !scene.graph->HasCompositionInertia());
}

// 같은 갱신에서 다시 평가해도 결과가 같고 다음 평가가 달라지지 않는다.
TEST(AnimationGraphInertia_EvaluatingTwice) {
    SwitchScene scene;
    REQUIRE(scene.started);
    scene.Settle();
    for (const float left : {QuarterLeft, HalfLeft, 1.0f - QuarterLeft, 0.0f}) {
        CHECK(Near(scene.Switch(false, QuarterSecond), left, PlayTolerance));
        const float x = scene.X();
        REQUIRE(scene.Evaluate());
        CHECK(scene.X() == x);
    }
}

// 평가하지 않은 갱신의 시간도 흐르고, 요청은 다음 평가까지 남는다.
TEST(AnimationGraphInertia_SkippedEvaluations) {
    SwitchScene scene;
    REQUIRE(scene.started);
    scene.Settle();
    scene.Choose(false);
    REQUIRE(scene.Update(QuarterSecond));
    CHECK(Near(scene.Slide(QuarterSecond), HalfLeft, PlayTolerance));
}

// 물어보기만 하면 목표 자세를 주고, 요청과 기록을 바꾸지 않는다.
TEST(AnimationGraphInertia_QueryChangesNothing) {
    SwitchScene scene;
    REQUIRE(scene.started);
    scene.Settle();
    AnimationGraphEvaluation query;
    query.isQuery = true;
    scene.Choose(false);
    for (const float left : {QuarterLeft, HalfLeft}) {
        REQUIRE(scene.Update(QuarterSecond));
        REQUIRE(scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseCurves, query));
        CHECK(scene.X() == 0.0f);
        REQUIRE(scene.Evaluate());
        CHECK(Near(scene.X(), left, PlayTolerance));
        REQUIRE(scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseCurves, query));
        CHECK(scene.X() == 0.0f && scene.BuffersAreFree());
    }
}

// 커브로 정하는 가중은 마지막 평가의 커브를 읽는다. 물어본 것은 평가로 치지 않는다.
TEST(AnimationGraphInertia_QueryKeepsNoCurves) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f) && scene.AddHold(5.0f) &&
            scene.clips.AddCurve(0, "Lead", 1.0f, 1.0f) &&
            scene.clips.AddCurve(1, "Lead", 1.0f, 1.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.BlendBy(2, 3, {}, [](NodePropertyWriter& writer) noexcept {
        return writer.WriteEnum("source", AnimationWeightSource::Curve) &&
               writer.WriteText("curveName", "Lead");
    });
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start() && scene.Update(QuarterSecond));
    AnimationGraphEvaluation query;
    query.isQuery = true;
    REQUIRE(scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseCurves, query));
    CHECK(scene.X() == 1.0f && scene.poseCurves.Get(scene.N("Lead")) == 1.0f);
    CHECK(scene.Slide(QuarterSecond) == 1.0f);
    CHECK(scene.Slide(QuarterSecond) == 5.0f);
}

// 다시 살아난 노드는 예전 pose를 잊는다.
TEST(AnimationGraphInertia_ForgetsWhileIrrelevant) {
    InertiaScene scene;
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(1);
    (void)scene.AddInertialize(4);
    scene.AddSwitchedClips();
    REQUIRE(scene.Start());
    CHECK(scene.Slide(QuarterSecond) == 1.0f && scene.Slide(QuarterSecond) == 1.0f);
    scene.Set(weight, 0.0f);
    CHECK(scene.Slide(QuarterSecond) == 0.0f);
    scene.Set(weight, 1.0f);
    CHECK(scene.Switch(false, QuarterSecond) == 0.0f);
    CHECK(scene.Slide(QuarterSecond) == 0.0f);
}

TEST(AnimationGraphInertia_ResetForgets) {
    SwitchScene scene;
    REQUIRE(scene.started);
    scene.Settle();
    CHECK(Near(scene.Switch(false, QuarterSecond), QuarterLeft, PlayTolerance));
    scene.graph->Reset();
    CHECK(scene.Slide(QuarterSecond) == 0.0f);
}

// 순간 이동한 프레임에는 섞지 않는다.
TEST(AnimationGraphInertia_Teleport) {
    for (const bool teleports : {false, true}) {
        SwitchScene scene;
        REQUIRE(scene.started);
        AnimationGraphEvaluation options;
        options.teleportDistance = 100.0f;
        const auto slide = [&](bool value) noexcept {
            scene.Choose(value);
            CHECK(
                scene.Update(QuarterSecond) &&
                scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseCurves, options));
            return scene.X();
        };
        CHECK(slide(true) == 1.0f && slide(true) == 1.0f);
        options.componentToWorld.translation.x = teleports ? 1000.0 : 0.0;
        CHECK(Near(slide(false), teleports ? 0.0f : QuarterLeft, PlayTolerance));
    }
}

// 요청에 프로필이 없으면 노드의 것을 쓴다.
TEST(AnimationGraphInertia_DefaultProfile) {
    SwitchScene fast("Fast");
    REQUIRE(fast.started);
    fast.Settle();
    CHECK(fast.binding->Warnings().IsEmpty());
    CHECK(Near(fast.Switch(false, QuarterSecond), HalfLeft, PlayTolerance));
    CHECK(fast.Slide(QuarterSecond) == 0.0f);

    SwitchScene slow("Slow");
    REQUIRE(slow.started);
    slow.Settle();
    CHECK(Near(slow.Switch(false, QuarterSecond), EvaluateInertialOffset(1.0f, 0.0f, 0.25f, 2.0f),
               PlayTolerance));
}

// 없는 프로필은 경고하고 모든 본을 함께 섞는다.
TEST(AnimationGraphInertia_MissingProfileIsAWarning) {
    SwitchScene scene("Nowhere");
    REQUIRE(scene.started && scene.binding->Warnings().Size() == 1);
    const AnimationGraphWarning& warning = scene.binding->Warnings()[0];
    CHECK(warning.kind == AnimationGraphWarningKind::MissingBlendProfile && warning.index == 1 &&
          warning.name == scene.N("Nowhere"));
    scene.Settle();
    CHECK(Near(scene.Switch(false, QuarterSecond), QuarterLeft, PlayTolerance));
}

// --- 요청의 길 ---

// 가장 가까운 관성 노드 하나만 받는다. 둘이 받으면 차이를 두 번 더한다.
TEST(AnimationGraphInertia_NearestNodeTakesTheRequest) {
    InertiaScene scene;
    (void)scene.AddInertialize(2);
    (void)scene.AddInertialize(3);
    scene.AddSwitchedClips();
    REQUIRE(scene.Start());
    CHECK(scene.Slide(QuarterSecond) == 1.0f && scene.Slide(QuarterSecond) == 1.0f);
    CHECK(Near(scene.Switch(false, QuarterSecond), QuarterLeft, PlayTolerance));
    CHECK(Near(scene.Slide(QuarterSecond), HalfLeft, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

// 출력 <- 섞기(관성 <- 읽기, 읽기)이고 둘이 같은 저장한 pose를 읽는다. bothSides면 뒤의 읽기 앞에도
// 관성 노드가 있다.
struct SharedScene : InertiaScene {
    explicit SharedScene(bool bothSides, bool alwaysUpdate = false) noexcept {
        weight = Float("Weight", 0.5f);
        (void)Blend(2, 3, weight);
        Properties<AnimationTwoWayBlendProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteBool("alwaysUpdate", alwaysUpdate);
        });
        if (bothSides) {
            (void)AddInertialize(4);
            (void)AddInertialize(5);
            (void)UsePose(6);
            (void)UsePose(6);
        } else {
            (void)AddInertialize(4);
            (void)UsePose(5);
            (void)UsePose(5);
        }

        (void)SavePose(static_cast<uint32>(t.tables.poses.Size()) + 1);
        AddSwitchedClips();
        started = Start();
        CHECK(started);
    }

    void Settle() noexcept {
        CHECK(Slide(QuarterSecond) == 1.0f && Slide(QuarterSecond) == 1.0f);
    }

    AnimationValueRef weight;
    bool started = false;
};

TEST(AnimationGraphInertia_SavedPoseAsksEveryReader) {
    SharedScene both(true);
    REQUIRE(both.started);
    both.Settle();
    CHECK(Near(both.Switch(false, QuarterSecond), QuarterLeft, PlayTolerance));
    CHECK(both.graph->InertialRequests().IsEmpty() && both.BuffersAreFree());

    // 한쪽 길에는 받을 노드가 없어 컴포넌트가 받는다.
    SharedScene one(false);
    REQUIRE(one.started);
    one.Settle();
    CHECK(Near(one.Switch(false, QuarterSecond), QuarterLeft / 2.0f, PlayTolerance));
    CHECK(one.AsksComponent(1.0f) && one.graph->InertialRequests()[0].boneProfile.IsNone());
    CHECK(!one.graph->InertialRequests()[0].fromComposition);
}

// 갱신하지 않았거나 평가하지 않는 읽는 노드로는 올라가지 않는다.
TEST(AnimationGraphInertia_HiddenReadersAreSkipped) {
    for (const bool alwaysUpdate : {false, true}) {
        SharedScene scene(false, alwaysUpdate);
        REQUIRE(scene.started);
        scene.Set(scene.weight, 0.0f);
        scene.Settle();
        CHECK(Near(scene.Switch(false, QuarterSecond), QuarterLeft, PlayTolerance));
        CHECK(scene.graph->InertialRequests().IsEmpty());
    }
}

// 저장한 pose를 겹겹이 읽어도 한 번만 부탁한다.
TEST(AnimationGraphInertia_NestedSavedPoses) {
    InertiaScene scene;
    const AnimationValueRef half = scene.t.Constant(0.5f);
    (void)scene.AddInertialize(2);
    (void)scene.Blend(3, 4, half);
    (void)scene.UsePose(5);
    (void)scene.UsePose(5);
    (void)scene.SavePose(6);
    (void)scene.Blend(7, 8, half);
    (void)scene.UsePose(9);
    (void)scene.UsePose(9);
    (void)scene.SavePose(10);
    scene.AddSwitchedClips();
    REQUIRE(scene.Start());
    CHECK(scene.Slide(QuarterSecond) == 1.0f && scene.Slide(QuarterSecond) == 1.0f);
    CHECK(Near(scene.Switch(false, QuarterSecond), QuarterLeft, PlayTolerance));
    CHECK(Near(scene.Slide(QuarterSecond), HalfLeft, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty() && scene.BuffersAreFree());
}

// 보이지 않는 가지의 변화로 보이는 자세를 섞지 않는다.
TEST(AnimationGraphInertia_HiddenBranchesDoNotAsk) {
    InertiaScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const AnimationValueRef weight = scene.Float("Weight", 0.0f);
    (void)scene.AddInertialize(2);
    (void)scene.Blend(3, 4, weight);
    scene.Properties<AnimationTwoWayBlendProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteBool("alwaysUpdate", true); });
    (void)scene.PlayClip(2);
    scene.AddSwitchedClips();
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.125), 2.0f, PlayTolerance));
    CHECK(Near(scene.Switch(false, 0.125), 3.0f, PlayTolerance));
    // 이미 바뀌어 있으므로 다시 보여도 섞지 않는다.
    scene.Set(weight, 1.0f);
    CHECK(scene.Slide(0.125) == 0.0f);
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

// --- 고르기 ---

// 출력 <- 고르기다. 요청은 컴포넌트로 간다.
struct BareSwitchScene : InertiaScene {
    explicit BareSwitchScene(float secondsToA = 1.0f, float secondsToB = 1.0f) noexcept {
        AddSwitchedClips(secondsToA, secondsToB);
        started = Start();
        CHECK(started);
    }

    bool started = false;
};

TEST(AnimationGraphInertia_SelectSwitchesAtOnce) {
    BareSwitchScene scene(0.5f, 0.75f);
    REQUIRE(scene.started);
    // 첫 갱신은 이을 자세가 없다.
    CHECK(scene.Switch(true, QuarterSecond) == 1.0f && scene.graph->InertialRequests().IsEmpty());
    CHECK(scene.Switch(false, 0.0) == 0.0f && scene.AsksComponent(0.75f));
    scene.graph->ClearInertialRequests();
    CHECK(scene.graph->InertialRequests().IsEmpty());
    CHECK(scene.Slide(QuarterSecond) == 0.0f && scene.graph->InertialRequests().IsEmpty());
    // 바로 되돌려도 시간은 줄지 않는다.
    CHECK(scene.Switch(true, QuarterSecond) == 1.0f && scene.AsksComponent(0.5f));
}

TEST(AnimationGraphInertia_SelectWithoutADurationDoesNotAsk) {
    for (const float seconds : {0.0f, -1.0f}) {
        BareSwitchScene scene(seconds, seconds);
        REQUIRE(scene.started);
        CHECK(scene.Switch(true, QuarterSecond) == 1.0f &&
              scene.Switch(false, QuarterSecond) == 0.0f);
        CHECK(scene.graph->InertialRequests().IsEmpty());
    }
}

// 비우지 않은 요청은 남고, 겹치면 짧은 쪽이다. 평가하지 않아도 쌓이지 않는다.
TEST(AnimationGraphInertia_RequestsDoNotPileUp) {
    constexpr uint32 Updates = 200;
    BareSwitchScene bare(0.5f, 0.75f);
    REQUIRE(bare.started);
    CHECK(bare.Switch(true, QuarterSecond) == 1.0f && bare.Switch(false, QuarterSecond) == 0.0f);
    CHECK(bare.Slide(QuarterSecond) == 0.0f && bare.AsksComponent(0.75f));
    CHECK(bare.Switch(true, QuarterSecond) == 1.0f && bare.AsksComponent(0.5f));

    SwitchScene scene;
    REQUIRE(scene.started);
    for (const auto& binding : {bare.binding, scene.binding}) {
        NFailAllocator counting(scene.Memory());
        AnimationGraphInstance instance(counting);
        REQUIRE(instance.Initialize(binding));
        const auto update = [&](uint32 index) noexcept {
            scene.Choose(index % 2 == 0);
            AnimationGraphStep step;
            step.deltaSeconds = 0.0625;
            return instance.SetParameters(scene.values.View()) && instance.Update(step);
        };
        constexpr uint32 WarmUpdates = 8;
        for (uint32 index = 0; index < WarmUpdates; ++index) {
            REQUIRE(update(index));
        }

        counting.FailFromAttempt(1);
        bool updated = true;
        for (uint32 index = 0; index < Updates; ++index) {
            updated = updated && update(index);
        }

        CHECK(updated && counting.Attempts() == 0 && instance.InertialRequests().Size() <= 1);
        counting.DisableFailure();
    }
}

// --- 슬롯 ---

// 출력 <- 관성 <- 슬롯 <- 클립 0이다.
struct SlotInertiaScene : InertiaScene {
    explicit SlotInertiaScene(bool inertialize, StringView profile = {}) noexcept {
        CHECK(slotGroups.TryPushBack(AnimationSlotGroupMember{N("Arms"), N("Group")}));
        if (inertialize) {
            (void)AddInertialize(2, profile);
            (void)AddSlot(3);
        } else {
            (void)AddSlot(2);
        }

        (void)PlayClip(0);
        started = Start();
        CHECK(started);
    }

    void Settle() noexcept {
        CHECK(SlideWithSlots(QuarterSecond) == 1.0f && SlideWithSlots(QuarterSecond) == 1.0f);
    }

    bool started = false;
};

TEST(AnimationGraphInertia_SlotPassesTheRequest) {
    SlotInertiaScene scene(true);
    REQUIRE(scene.started);
    scene.Settle();
    REQUIRE(!scene.Play(scene.MakeInertial(1)).IsNull());
    for (const float left : {QuarterLeft, HalfLeft, 1.0f - QuarterLeft, 0.0f}) {
        CHECK(Near(scene.SlideWithSlots(QuarterSecond), left, PlayTolerance));
        // 마지막 평가에서 끝나므로 그 갱신까지는 남아 있다.
        CHECK(scene.graph->HasCompositionInertia());
        CHECK(scene.graph->InertialRequests().IsEmpty());
    }

    CHECK(scene.SlideWithSlots(QuarterSecond) == 0.0f && !scene.graph->HasCompositionInertia());
}

// 컴포지션의 프로필이 노드의 것보다 먼저다.
TEST(AnimationGraphInertia_SlotRequestKeepsItsProfile) {
    SlotInertiaScene scene(true, "Slow");
    REQUIRE(scene.started);
    scene.Settle();
    const SlotScene::Data composition = scene.MakeInertial(1);
    composition->blendIn.boneProfile = scene.N("Fast");
    REQUIRE(!scene.Play(composition).IsNull());
    CHECK(Near(scene.SlideWithSlots(QuarterSecond), HalfLeft, PlayTolerance));
}

// 같은 그룹의 다른 슬롯에서 재생해도 부탁하고, 다른 그룹이면 부탁하지 않는다.
TEST(AnimationGraphInertia_SlotLooksAtItsGroup) {
    SlotInertiaScene scene(false);
    REQUIRE(scene.started);
    scene.Settle();
    REQUIRE(!scene.Play(scene.MakeInertial(1, FaceSlot)).IsNull());
    CHECK(scene.SlideWithSlots(QuarterSecond) == 1.0f && scene.graph->InertialRequests().IsEmpty());

    const SlotScene::Data arms = scene.MakeInertial(1, "Arms");
    arms->slotGroup = scene.N("Group");
    REQUIRE(!scene.Play(arms).IsNull());
    CHECK(scene.SlideWithSlots(QuarterSecond) == 1.0f && scene.AsksComponent(1.0f));
    CHECK(scene.graph->InertialRequests()[0].fromComposition);
    // 그래프의 관성 노드에는 없다.
    CHECK(!scene.graph->HasCompositionInertia());
}

TEST(AnimationGraphInertia_RequestsAreReadOnlyWhenAsked) {
    SlotInertiaScene scene(true);
    REQUIRE(scene.started);
    scene.Settle();
    REQUIRE(!scene.Play(scene.MakeInertial(1)).IsNull());
    scene.Frame(QuarterSecond);
    AnimationGraphStep step = scene.SlotStep(QuarterSecond);
    step.readsInertialRequests = false;
    REQUIRE(scene.Update(step) && scene.Evaluate());
    CHECK(scene.X() == 0.0f && !scene.graph->HasCompositionInertia());
    CHECK(scene.player.InertialRequests().Size() == 1);
}

// 고르기가 부탁한 관성은 컴포지션의 것으로 세지 않는다.
TEST(AnimationGraphInertia_SelectIsNotAComposition) {
    SwitchScene scene;
    REQUIRE(scene.started);
    scene.Settle();
    (void)scene.Switch(false, QuarterSecond);
    (void)scene.Slide(QuarterSecond);
    CHECK(!scene.graph->HasCompositionInertia());
}

// --- 커브와 프로그램 ---

TEST(AnimationGraphInertia_CurvesCanBeSkipped) {
    SlotScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f) && scene.AddHold(3.0f) &&
            scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f) &&
            scene.clips.AddCurve(1, "Smile", 3.0f, 3.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.AddSlot(2);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    AnimationGraphEvaluation options;
    options.evaluatesCurves = false;
    const auto evaluates = [&]() noexcept {
        return scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseCurves, options);
    };
    REQUIRE(scene.Update(QuarterSecond) && evaluates());
    CHECK(scene.X() == 1.0f && scene.poseCurves.Size() == 0);
    (void)scene.PlayInSlot(1);
    scene.Frame(0.125);
    REQUIRE(scene.Update(scene.SlotStep(0.125)) && evaluates());
    CHECK(Near(scene.X(), 2.0f, PlayTolerance) && scene.poseCurves.Size() == 0);
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.poseCurves.Get(scene.N("Smile")), 2.0f, PlayTolerance));
}

// 요청이 컴포넌트까지 갈 수 있는 그래프인지다.
TEST(AnimationGraphInertia_ProgramKnowsWhoTakesTheRequests) {
    BareSwitchScene bare;
    SwitchScene taken;
    SharedScene one(false);
    SharedScene both(true);
    SlotInertiaScene slot(false);
    REQUIRE(bare.started && taken.started && one.started && both.started && slot.started);
    CHECK(bare.data->program->UsesComponentInertia());
    CHECK(!taken.data->program->UsesComponentInertia());
    CHECK(one.data->program->UsesComponentInertia());
    CHECK(!both.data->program->UsesComponentInertia());
    // 컴포지션은 로드할 때 컴포넌트가 따로 안다.
    CHECK(!slot.data->program->UsesComponentInertia());

    InertiaScene blend;
    (void)blend.AddSwitch(2, 3, 1.0f, 1.0f, AnimationSelectTransition::Blend);
    (void)blend.PlayClip(0);
    (void)blend.PlayClip(1);
    REQUIRE(blend.Start());
    CHECK(!blend.data->program->UsesComponentInertia());
}

// --- 할당 실패 ---

// 실패한 갱신은 요청을 잃지 않는다. 다음 갱신이 다시 읽는다.
TEST(AnimationGraphInertia_FailedUpdateKeepsTheRequest) {
    constexpr uint64 MaxAttempts = 64;
    SlotInertiaScene scene(true);
    REQUIRE(scene.started);
    // 재생은 한 번만 진행하고 요청을 비우지 않는다.
    REQUIRE(!scene.Play(scene.MakeInertial(1)).IsNull());
    scene.Frame(QuarterSecond);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
        NFailAllocator failing(scene.Memory());
        AnimationGraphInstance instance(failing);
        AnimationGraphStep before;
        before.deltaSeconds = QuarterSecond;
        const auto evaluate = [&]() noexcept {
            return instance.Evaluate(scene.clips.required, scene.pose, scene.poseCurves);
        };
        failing.DisableFailure();
        REQUIRE(instance.Initialize(scene.binding) && instance.Update(before) && evaluate());
        CHECK(scene.X() == 1.0f);

        failing.FailOnAttempt(attempt);
        const auto updated = instance.Update(scene.SlotStep(QuarterSecond));
        if (!updated) {
            ++failures;
            failing.DisableFailure();
            CHECK(updated.Error() == ErrorCode::OutOfMemory);
            const auto stale = evaluate();
            CHECK(!stale && stale.Error() == ErrorCode::NotReady);
            REQUIRE(instance.Update(scene.SlotStep(0.0)) && instance.HasCompositionInertia() &&
                    evaluate());
            // 실패한 갱신도 시간을 진행했을 수 있다. 어느 쪽이든 섞는 중이다.
            CHECK(scene.X() > HalfLeft);
            continue;
        }

        const auto evaluated = evaluate();
        failing.DisableFailure();
        finished = evaluated.IsOk();
        if (finished) {
            CHECK(Near(scene.X(), QuarterLeft, PlayTolerance));
            continue;
        }

        ++failures;
        CHECK(evaluated.Error() == ErrorCode::OutOfMemory);
        // 관성을 잃었으면 목표 자세이고, 아니면 이어서 섞는다.
        REQUIRE(evaluate());
        CHECK(scene.X() == 0.0f || Near(scene.X(), QuarterLeft, PlayTolerance));
    }

    CHECK(finished && failures > 0);
}

// 컴포넌트에 부탁하지 못한 고르기는 바꾸지 않은 채로 있다가 다음 갱신에서 다시 바꾼다.
TEST(AnimationGraphInertia_FailedSelectAsksAgain) {
    BareSwitchScene scene;
    REQUIRE(scene.started);
    NFailAllocator failing(scene.Memory());
    AnimationGraphInstance instance(failing);
    AnimationGraphStep step;
    step.deltaSeconds = QuarterSecond;
    failing.DisableFailure();
    REQUIRE(instance.Initialize(scene.binding) && instance.SetParameters(scene.values.View()) &&
            instance.Update(step));
    scene.Choose(false);
    REQUIRE(instance.SetParameters(scene.values.View()));
    failing.FailFromAttempt(1);
    CHECK(!instance.Update(step) && instance.InertialRequests().IsEmpty());
    failing.DisableFailure();
    REQUIRE(instance.Update(step) &&
            instance.Evaluate(scene.clips.required, scene.pose, scene.poseCurves));
    CHECK(scene.X() == 0.0f && instance.InertialRequests().Size() == 1);
}

} // namespace animation_graph_inertia_tests
