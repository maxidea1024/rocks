#include "AnimationGraphSlotTestScene.h"

#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/Composition/AnimationSlotScratch.h>
#include <Base/InitializerList.h>

// 슬롯 노드다(Docs/Design/AnimationGraph 15.7절).
namespace animation_graph_slot_tests {

using namespace animation_graph_play_test;

// 출력 <- 슬롯 <- 클립 0이다. 클립 0은 x가 1초에 0에서 8로 가고 클립 1은 늘 40이다.
struct BodyScene : SlotScene {
    explicit BodyScene(bool alwaysUpdateSource = false) noexcept {
        REQUIRE(ready && AddSlide(0.0f, 8.0f) && AddHold(40.0f) &&
                clips.AddCurve(0, "Smile", 1.0f, 1.0f) && clips.AddCurve(1, "Smile", 3.0f, 3.0f) &&
                clips.AddEvent(0, 0.0f, 1.0f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)AddSlot(2, BodySlot, alwaysUpdateSource);
        (void)PlayClip(0);
        started = Start();
        CHECK(started);
    }

    // 바탕의 구간 이벤트가 비활성으로 나왔는지다.
    bool IsSourceInactive(double seconds) noexcept {
        Frame(seconds);
        AnimationGraphEventStep events{random};
        AnimationGraphStep step = SlotStep(seconds);
        step.events = &events;
        CHECK(Update(step) && graph->Events().Size() == 1);
        return !graph->Events().IsEmpty() && graph->Events()[0].fromInactive;
    }

    bool started = false;
};

TEST(AnimationGraphSlot_NothingPlayingIsTheSource) {
    BodyScene scene;
    REQUIRE(scene.started);
    Array<Transform3f> expected(scene.Memory());
    // 재생기가 없는 컴포넌트와, 있지만 재생이 없는 컴포넌트다.
    REQUIRE(scene.Update(0.25) && scene.Evaluate());
    scene.EvaluateClip(0, 0.25, expected);
    CHECK(scene.SameNormalized(expected));
    REQUIRE(scene.Update(scene.SlotStep(0.25)) && scene.Evaluate());
    scene.EvaluateClip(0, 0.5, expected);
    CHECK(scene.SameNormalized(expected));
    CHECK(scene.poseChannels.curves.Get(scene.N("Smile")) == 1.0f);
    // 그래프를 갱신하지 않는 동안 시작할 재생을 위해 비율은 적어 둔다.
    REQUIRE(scene.graph->SlotShares().Size() == 1);
    CHECK(scene.graph->SlotShares()[0].rootMotion == 1.0f);
    // 다른 슬롯의 재생도 이 노드를 바꾸지 않는다.
    (void)scene.PlayInSlot(1, FaceSlot);
    CHECK(Near(scene.SlideAll(0.25), 6.0f, PlayTolerance));
    CHECK(scene.BuffersAreFree());
}

TEST(AnimationGraphSlot_BlendsLikeTheFunction) {
    BodyScene scene;
    REQUIRE(scene.started);
    (void)scene.PlayInSlot(1);
    scene.Frame(0.125);
    REQUIRE(scene.Update(scene.SlotStep(0.5)) && scene.Evaluate());

    Array<Transform3f> source(scene.Memory());
    Array<Transform3f> expected(scene.Memory());
    scene.EvaluateClip(0, 0.5, source);
    REQUIRE(expected.TryResize(PlayBoneCount));
    Array<AnimationSlotPlayback> playbacks(scene.Memory());
    REQUIRE(scene.player.CollectSlot(scene.N(BodySlot), playbacks) && playbacks.Size() == 1);
    PoseChannels sourceChannels(scene.Memory());
    PoseChannels channels(scene.Memory());
    REQUIRE(sourceChannels.curves.TrySet(scene.N("Smile"), 1.0f));
    AnimationSlotScratch scratch(scene.Memory());
    REQUIRE(EvaluateAnimationSlot(scene.clips.bones, scene.clips.required, playbacks.View(), {},
                                  source.View(), sourceChannels, expected.View(), channels,
                                  scratch));
    CHECK(scene.SameNormalized(expected));
    CHECK(scene.poseChannels.curves.Get(scene.N("Smile")) == channels.curves.Get(scene.N("Smile")));
    // (4 + 40) / 2와 (1 + 3) / 2다.
    CHECK(Near(scene.X(), 22.0f, PlayTolerance));
    CHECK(Near(channels.curves.Get(scene.N("Smile")), 2.0f, PlayTolerance));
    CHECK(scene.BuffersAreFree());
}

TEST(AnimationGraphSlot_CoveredSourceStops) {
    for (const bool alwaysUpdateSource : {false, true}) {
        BodyScene scene(alwaysUpdateSource);
        REQUIRE(scene.started);
        CHECK(Near(scene.SlideAll(0.25), 2.0f, PlayTolerance));
        const AnimationCompositionHandle handle = scene.PlayInSlot(1);
        CHECK(Near(scene.SlideAll(0.25), 40.0f, PlayTolerance));
        // 바로 끝낸다. 덮인 동안 멈췄던 바탕은 0.25초에서 이어 간다.
        REQUIRE(scene.player.Stop(handle, SlotBlend(0.0f)));
        const float seconds = alwaysUpdateSource ? 0.75f : 0.5f;
        CHECK(Near(scene.SlideAll(0.25), 8.0f * seconds, PlayTolerance));
        CHECK(scene.BuffersAreFree());
    }
}

// 덮이는 중이거나 다 덮인 바탕은 비활성이다.
TEST(AnimationGraphSlot_SourceIsInactiveWhileItIsCovered) {
    BodyScene scene(true);
    REQUIRE(scene.started);
    CHECK(!scene.IsSourceInactive(0.0625));
    const AnimationCompositionHandle handle = scene.PlayInSlot(1);
    CHECK(scene.IsSourceInactive(0.125));
    CHECK(scene.IsSourceInactive(0.125));
    CHECK(scene.IsSourceInactive(0.0625));
    // 가중이 다시 커지면 활성이다.
    REQUIRE(scene.player.Stop(handle));
    CHECK(!scene.IsSourceInactive(0.125));
}

// 섞는 도중에 처음 갱신하는 바탕은 활성이다.
TEST(AnimationGraphSlot_FirstUpdateIsActive) {
    BodyScene scene;
    REQUIRE(scene.started);
    (void)scene.PlayInSlot(1);
    CHECK(!scene.IsSourceInactive(0.125));
    CHECK(scene.IsSourceInactive(0.0625));
}

TEST(AnimationGraphSlot_AdditiveKeepsTheSource) {
    BodyScene scene;
    REQUIRE(scene.started);
    // 기준 pose와의 차이가 x로 40이다.
    AnimationClipData& clip = scene.clips.Clip(1);
    clip.additiveType = AdditiveType::LocalSpace;
    clip.additiveBasePose = AdditiveBasePose::RefPose;
    const SlotScene::Data composition = scene.MakeComposition(1);
    composition->tracks[0].additiveType = AdditiveType::LocalSpace;
    (void)scene.Play(composition);
    CHECK(Near(scene.SlideAll(0.25), 42.0f, PlayTolerance));
    // 다 덮었어도 바탕은 계속 간다.
    CHECK(Near(scene.SlideAll(0.25), 44.0f, PlayTolerance));
}

TEST(AnimationGraphSlot_EvaluatesTheLastUpdate) {
    BodyScene scene;
    REQUIRE(scene.started);
    SlotScene::Data composition = scene.MakeComposition(1);
    const WeakPtr<AnimationCompositionData> kept = composition;
    const AnimationCompositionHandle handle = scene.Play(composition);
    composition.Reset();
    const float shown = scene.SlideAll(0.125);
    // 갱신하지 않고 컴포지션만 진행한다. 끝나 사라진 뒤에도 같은 자세다.
    scene.Frame(0.0625);
    REQUIRE(scene.Evaluate());
    CHECK(scene.X() == shown);
    REQUIRE(scene.player.Stop(handle, SlotBlend(0.0f)));
    scene.Frame(0.125);
    scene.Frame(0.125);
    REQUIRE(!scene.player.Find(handle) && scene.Evaluate());
    CHECK(scene.X() == shown && !kept.IsExpired());
    // 다음 갱신이 놓는다.
    REQUIRE(scene.Update(scene.SlotStep(0.125)));
    CHECK(kept.IsExpired());
}

TEST(AnimationGraphSlot_ResetForgetsThePlayback) {
    BodyScene scene;
    REQUIRE(scene.started);
    (void)scene.PlayInSlot(1);
    CHECK(Near(scene.SlideAll(0.25), 40.0f, PlayTolerance));
    CHECK(scene.graph->SlotShares().Size() == 1);
    scene.graph->Reset();
    CHECK(scene.graph->SlotShares().IsEmpty());
    REQUIRE(scene.Update(0.25) && scene.Evaluate());
    CHECK(Near(scene.X(), 2.0f, PlayTolerance));
}

// --- root motion ---

// 출력 <- 섞기(슬롯(클립 0), 슬롯(클립 0), weight)다. 클립 1은 1초에 root가 x로 10만큼 간다.
struct ShareScene : SlotScene {
    explicit ShareScene(StringView second) noexcept {
        REQUIRE(ready && AddHold(0.0f) && clips.AddMover(1, 1, 10.0f));
        weight = Float("Weight", 0.25f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Blend(2, 3, weight);
        (void)AddSlot(4);
        (void)AddSlot(5, second);
        (void)PlayClip(0);
        (void)PlayClip(0);
        started = Start();
        CHECK(started);
    }

    // slot의 비율을 더한 것이다.
    float ShareOf(StringView slot) noexcept {
        float share = 0.0f;
        for (const AnimationGraphSlotShare& each : graph->SlotShares()) {
            share += each.slot == N(slot) ? each.rootMotion : 0.0f;
        }

        return share;
    }

    AnimationValueRef weight;
    bool started = false;
};

TEST(AnimationGraphSlot_SharesFollowTheWeights) {
    ShareScene scene(FaceSlot);
    REQUIRE(scene.started);
    CHECK(scene.binding->Slots().Size() == 2);
    (void)scene.PlayInSlot(1);
    (void)scene.SlideAll(0.125);
    // 재생이 없는 슬롯도 적는다. 재생의 가중은 비율에 넣지 않는다.
    CHECK(scene.graph->SlotShares().Size() == 2);
    CHECK(Near(scene.ShareOf(BodySlot), 0.75f, PlayTolerance));
    CHECK(Near(scene.ShareOf(FaceSlot), 0.25f, PlayTolerance));
    (void)scene.PlayInSlot(1, FaceSlot);
    (void)scene.SlideAll(0.125);
    CHECK(Near(scene.ShareOf(FaceSlot), 0.25f, PlayTolerance));
    // 갱신하지 않은 슬롯은 빠진다.
    scene.Set(scene.weight, 0.0f);
    (void)scene.SlideAll(0.125);
    CHECK(scene.graph->SlotShares().Size() == 1);
    CHECK(Near(scene.ShareOf(BodySlot), 1.0f, PlayTolerance));
}

TEST(AnimationGraphSlot_TheSameSlotTwiceAddsUp) {
    ShareScene scene(BodySlot);
    REQUIRE(scene.started);
    CHECK(scene.binding->Slots().Size() == 1);
    (void)scene.PlayInSlot(1);
    (void)scene.SlideAll(0.125);
    CHECK(scene.graph->SlotShares().Size() == 2);
    CHECK(Near(scene.ShareOf(BodySlot), 1.0f, PlayTolerance));
}

TEST(AnimationGraphSlot_RootLocksAreSeparate) {
    for (const bool lockSlotRoot : {false, true}) {
        SlotScene scene;
        REQUIRE(scene.ready && scene.clips.AddMover(1, 1, 10.0f) &&
                scene.clips.AddMover(1, 1, 20.0f));
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.AddSlot(2);
        (void)scene.PlayClip(0);
        REQUIRE(scene.Start());
        (void)scene.PlayInSlot(1);
        scene.Frame(0.125);
        AnimationGraphStep step = scene.SlotStep(0.5);
        step.lockRoot = !lockSlotRoot;
        step.lockSlotRoot = lockSlotRoot;
        REQUIRE(scene.Update(step) && scene.Evaluate());
        // 반씩 섞는다. 클립 0은 5, 컴포지션은 0.125초의 2.5에 있다.
        CHECK(Near(scene.X(Root), lockSlotRoot ? 2.5f : 1.25f, PlayTolerance));
    }
}

// --- 연결과 메모리 ---

TEST(AnimationGraphSlot_MissingSlotIsAWarning) {
    SlotScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f) && scene.AddHold(40.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const uint32 slot = scene.AddSlot(2, "Legs");
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    REQUIRE(scene.binding->Warnings().Size() == 1);
    const AnimationGraphWarning& warning = scene.binding->Warnings()[0];
    CHECK(warning.kind == AnimationGraphWarningKind::MissingSlot && warning.index == slot &&
          warning.name == scene.N("Legs"));
    CHECK(scene.binding->Slots().IsEmpty());
    (void)scene.PlayInSlot(1, "Legs");
    CHECK(Near(scene.SlideAll(0.25), 1.0f, PlayTolerance));
}

TEST(AnimationGraphSlot_NamelessSlotIsRefused) {
    SlotScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.AddSlot(2, "");
    (void)scene.PlayClip(0);
    const auto bound = scene.Bind(scene.Memory());
    CHECK(!bound && bound.Error() == ErrorCode::CorruptData);
}

// 실패한 갱신은 마지막으로 성공한 비율을 남긴다.
TEST(AnimationGraphSlot_FailedUpdateKeepsTheShares) {
    BodyScene scene;
    REQUIRE(scene.started);
    (void)scene.PlayInSlot(1);
    scene.Frame(0.125);
    NFailAllocator failing(scene.Memory());
    constexpr uint64 MaxFailures = 64;
    constexpr uint32 AddedPlaybacks = 32;
    bool updated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxFailures && !updated; ++attempt) {
        failing.DisableFailure();
        AnimationGraphInstance instance(failing);
        REQUIRE(instance.Initialize(scene.binding));
        failing.FailOnAttempt(attempt);
        const auto result = instance.Update(scene.SlotStep(0.125));
        failing.DisableFailure();
        updated = result.IsOk();
        if (!updated) {
            ++failures;
            CHECK(result.Error() == ErrorCode::OutOfMemory && instance.SlotShares().IsEmpty());
            REQUIRE(instance.Update(scene.SlotStep(0.125)));
        }

        CHECK(instance.SlotShares().Size() == 1);
        REQUIRE(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        // 실패한 갱신도 시간을 일부 진행했을 수 있으므로 한 번에 된 것만 본다. (1 + 40) / 2다.
        CHECK(!updated || Near(scene.X(), 20.5f, PlayTolerance));
    }

    CHECK(updated && failures > 0);

    // 성공한 적이 있는 인스턴스에 재생을 더해 담을 자리를 모자라게 한다.
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding) && instance.Update(scene.SlotStep(0.125)));
    for (uint32 added = 0; added < AddedPlaybacks; ++added) {
        AnimationCompositionPlaySettings settings;
        settings.stopOthersInGroup = false;
        AnimationCompositionPlaySource source;
        source.data = scene.MakeComposition(1);
        auto made = SharedPtr<AnimationCompositionBinding>::TryMake(scene.Memory(), scene.Memory());
        Array<SharedAnimationClipWarning> warnings(scene.Memory());
        REQUIRE(made && BuildAnimationCompositionBinding(scene.clips.bones, *source.data,
                                                         *made.Value(), warnings));
        source.binding = made.Value();
        REQUIRE(scene.player.Play(source, settings));
    }

    scene.Frame(0.0625);
    failing.FailFromAttempt(1);
    CHECK(!instance.Update(scene.SlotStep(0.0625)));
    failing.DisableFailure();
    CHECK(instance.SlotShares().Size() == 1 && instance.SlotShares()[0].rootMotion == 1.0f);
}

TEST(AnimationGraphSlot_StopsAllocatingAfterAWhile) {
    constexpr uint32 WarmUpdates = 8;
    BodyScene scene;
    REQUIRE(scene.started);
    (void)scene.PlayInSlot(1);
    NFailAllocator counting(scene.Memory());
    AnimationGraphInstance instance(counting);
    REQUIRE(instance.Initialize(scene.binding));
    const auto runs = [&]() noexcept {
        scene.Frame(0.0125);
        return instance.Update(scene.SlotStep(0.0125)) &&
               instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
    };
    for (uint32 warm = 0; warm < WarmUpdates; ++warm) {
        REQUIRE(runs());
    }

    counting.FailFromAttempt(1);
    CHECK(runs() && counting.Attempts() == 0);
    counting.DisableFailure();
}

} // namespace animation_graph_slot_tests
