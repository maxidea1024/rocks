#include "AnimationGraphLayerTestScene.h"

#include <AnimationGraph/Trace/AnimationCapturedPose.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <Base/Compiler.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>

#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

// 도는 그래프의 노드가 낸 자세를 남긴다(Docs/Design/AnimationGraph 28.2절).
namespace animation_graph_pose_capture_tests {

using namespace animation_graph_play_test;

using State = AnimationPoseCaptureState;
using Key = AnimationPoseCaptureKey;

ContentHash HashOf(uint8 value) noexcept {
    ContentHash hash;
    hash.bytes[0] = value;
    return hash;
}

// 시험이 만든 자료에는 프로그램의 해시가 없다. 주 그래프는 100, 불린 그래프는 번호 + 1로 둔다.
constexpr uint8 MainHash = 100;

void MarkPrograms(PlayScene& scene) noexcept {
    const_cast<AnimationGraphData&>(*scene.data).programHash = HashOf(MainHash);
    for (usize index = 0; index < scene.calledData.Size(); ++index) {
        const_cast<AnimationGraphData&>(*scene.calledData[index]).programHash =
            HashOf(static_cast<uint8>(index + 1));
    }
}

Key MainKey(uint32 node) noexcept {
    return Key{Name(), HashOf(MainHash), node};
}

// 새 열쇠가 있었는지다. 실패하면 시험도 실패한다.
bool Ask(AnimationGraphInstance& graph, Span<const Key> keys) noexcept {
    const auto asked = graph.DebugCapturePoses(keys);
    CHECK(asked);
    return asked && asked.Value();
}

bool Ask(AnimationGraphInstance& graph, const Key& key) noexcept {
    return Ask(graph, Span<const Key>(&key, 1));
}

bool IsState(const AnimationGraphInstance& graph, const Key& key, State state) noexcept {
    const AnimationCapturedPose* const pose = graph.DebugCapturedPose(key);
    return pose != nullptr && pose->state == state;
}

// child가 (x, 10, 0)인 자세를 남겼는지다. root는 움직이지 않는다.
bool ShowsX(const AnimationGraphInstance& graph, const Key& key, float x) noexcept {
    if (!IsState(graph, key, State::Captured)) {
        return false;
    }

    const AnimationCapturedPose& pose = *graph.DebugCapturedPose(key);
    return pose.component.Size() == PlayBoneCount && pose.bones.Size() == PlayBoneCount &&
           Near(pose.component[Child].translation.x, x, PlayTolerance) &&
           Near(pose.component[Child].translation.y, 10.0f, PlayTolerance) &&
           Near(pose.component[Tip].translation.x, x, PlayTolerance) &&
           Near(pose.component[Tip].translation.y, 20.0f, PlayTolerance);
}

// 출력(0) <- 섞기(1, 클립 0은 2번이고 클립 1은 3번)이다. 자리는 4와 10이다. hasEvent면 클립 0에
// 내내 이어지는 구간 이벤트가 있다.
struct MixScene : PlayScene {
    explicit MixScene(bool hasEvent = false) noexcept {
        REQUIRE(ready && AddHold(4.0f) && AddHold(10.0f) &&
                clips.AddCurve(0, "Smile", 1.0f, 1.0f) && clips.AddCurve(1, "Smile", 3.0f, 3.0f) &&
                (!hasEvent || clips.AddEvent(0, 0.0f, 1.0f)));
        weight = Float("Weight", 0.5f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Blend(2, 3, weight);
        (void)PlayClip(0);
        (void)PlayClip(1);
        started = Start();
        CHECK(started);
        if (started) {
            MarkPrograms(*this);
        }
    }

    AnimationValueRef weight;
    bool started = false;
};

// --- 부탁 ---

TEST(AnimationGraphPoseCapture_KeepsTheAskedNodes) {
    MixScene scene;
    REQUIRE(scene.started);
    AnimationGraphInstance& graph = *scene.graph;
    CHECK(graph.DebugCapturedPose(MainKey(1)) == nullptr);
    CHECK(!Ask(graph, Span<const Key>()));
    CHECK(Ask(graph, MainKey(1)) && !Ask(graph, MainKey(1)));
    CHECK(IsState(graph, MainKey(1), State::Waiting));

    CHECK(Near(scene.Slide(0.125), 7.0f, PlayTolerance));
    CHECK(ShowsX(graph, MainKey(1), 7.0f) && graph.DebugCapturedPose(MainKey(2)) == nullptr);
    CHECK(Near(graph.DebugCapturedPose(MainKey(1))->curves.Get(scene.N("Smile")), 2.0f,
               PlayTolerance));

    // 평가마다 새로 남기고 번호가 커진다.
    const uint64 first = graph.DebugCapturedPose(MainKey(1))->evaluation;
    scene.Set(scene.weight, 1.0f);
    CHECK(Near(scene.Slide(0.125), 10.0f, PlayTolerance));
    CHECK(ShowsX(graph, MainKey(1), 10.0f));
    CHECK(graph.DebugCapturedPose(MainKey(1))->evaluation > first);
    CHECK(scene.BuffersAreFree());
}

// 섞는 노드가 첫 입력의 버퍼를 이어받아 고친다.
TEST(AnimationGraphPoseCapture_InputsKeepTheirOwnPose) {
    MixScene scene;
    REQUIRE(scene.started);
    const Key keys[] = {MainKey(0), MainKey(1), MainKey(2), MainKey(3)};
    REQUIRE(Ask(*scene.graph, keys));
    CHECK(Near(scene.Slide(0.125), 7.0f, PlayTolerance));
    CHECK(ShowsX(*scene.graph, keys[0], 7.0f) && ShowsX(*scene.graph, keys[1], 7.0f));
    CHECK(ShowsX(*scene.graph, keys[2], 4.0f) && ShowsX(*scene.graph, keys[3], 10.0f));
    CHECK(Near(scene.graph->DebugCapturedPose(keys[2])->curves.Get(scene.N("Smile")), 1.0f,
               PlayTolerance));
}

TEST(AnimationGraphPoseCapture_NodesThatDoNotRun) {
    MixScene scene;
    REQUIRE(scene.started);
    // 가중이 0인 쪽, 없는 노드, 다른 판, 없는 그래프다.
    const Key keys[] = {MainKey(3), MainKey(40), Key{Name(), HashOf(1), 2},
                        Key{scene.N("Nowhere"), HashOf(MainHash), 2}};
    REQUIRE(Ask(*scene.graph, keys));
    scene.Set(scene.weight, 0.0f);
    CHECK(Near(scene.Slide(0.125), 4.0f, PlayTolerance));
    for (const Key& key : keys) {
        CHECK(IsState(*scene.graph, key, State::NotEvaluated));
    }

    // 다시 돌면 남고, 그만 돌면 앞의 것을 보이지 않는다.
    scene.Set(scene.weight, 0.5f);
    CHECK(Near(scene.Slide(0.125), 7.0f, PlayTolerance) && ShowsX(*scene.graph, keys[0], 10.0f));
    scene.Set(scene.weight, 0.0f);
    CHECK(Near(scene.Slide(0.125), 4.0f, PlayTolerance));
    CHECK(IsState(*scene.graph, keys[0], State::NotEvaluated));
}

TEST(AnimationGraphPoseCapture_EndsUnlessAskedAgain) {
    MixScene scene;
    REQUIRE(scene.started && scene.Update(0.125));
    AnimationGraphInstance& graph = *scene.graph;
    const Key kept = MainKey(1);
    const Key dropped = MainKey(2);
    const Key both[] = {kept, dropped};
    REQUIRE(Ask(graph, both));
    for (uint32 count = 0; count < AnimationPoseCaptureEvaluations; ++count) {
        REQUIRE(scene.Evaluate());
        CHECK(ShowsX(graph, kept, 7.0f) && ShowsX(graph, dropped, 4.0f));
        if (count == 10) {
            // 하나만 늘린다.
            CHECK(!Ask(graph, kept));
        }
    }

    REQUIRE(scene.Evaluate());
    CHECK(ShowsX(graph, kept, 7.0f) && graph.DebugCapturedPose(dropped) == nullptr);
    for (uint32 count = 0; count < 10; ++count) {
        REQUIRE(scene.Evaluate());
        CHECK(ShowsX(graph, kept, 7.0f));
    }

    REQUIRE(scene.Evaluate());
    CHECK(graph.DebugCapturedPose(kept) == nullptr);
    // 끝난 것은 새 부탁이다.
    CHECK(Ask(graph, kept) && IsState(graph, kept, State::Waiting));
}

// 묻기만 하는 평가는 화면의 자세가 아니다.
TEST(AnimationGraphPoseCapture_QueriesDoNotCount) {
    MixScene scene;
    REQUIRE(scene.started && scene.Update(0.125));
    AnimationGraphInstance& graph = *scene.graph;
    REQUIRE(Ask(graph, MainKey(1)));
    AnimationGraphEvaluation query;
    query.isQuery = true;
    for (uint32 count = 0; count <= AnimationPoseCaptureEvaluations; ++count) {
        REQUIRE(graph.Evaluate(scene.clips.required, scene.pose, scene.poseChannels, query));
    }

    CHECK(IsState(graph, MainKey(1), State::Waiting));
    REQUIRE(scene.Evaluate());
    CHECK(ShowsX(graph, MainKey(1), 7.0f));
    const uint64 evaluation = graph.DebugCapturedPose(MainKey(1))->evaluation;
    REQUIRE(graph.Evaluate(scene.clips.required, scene.pose, scene.poseChannels, query));
    CHECK(ShowsX(graph, MainKey(1), 7.0f) &&
          graph.DebugCapturedPose(MainKey(1))->evaluation == evaluation);
}

// 갱신하지 않은 그래프는 기준 자세를 내고 노드는 돌지 않는다. 앞의 자세를 지금 것처럼 보이지
// 않는다.
TEST(AnimationGraphPoseCapture_WithoutAnUpdateNothingIsKept) {
    MixScene scene;
    REQUIRE(scene.started);
    AnimationGraphInstance& graph = *scene.graph;
    REQUIRE(Ask(graph, MainKey(1)));
    CHECK(scene.Evaluate() && IsState(graph, MainKey(1), State::NotEvaluated));
    CHECK(Near(scene.Slide(0.125), 7.0f, PlayTolerance) && ShowsX(graph, MainKey(1), 7.0f));
    graph.Reset();
    CHECK(scene.Evaluate() && IsState(graph, MainKey(1), State::NotEvaluated));
}

// 갱신이 실패하면 평가도 실패한다. 다시 되면 새로 남긴다.
TEST(AnimationGraphPoseCapture_FailedUpdateKeepsNothing) {
    MixScene scene(true);
    REQUIRE(scene.started);
    NFailAllocator failing(scene.Memory());
    AnimationGraphInstance graph(failing);
    REQUIRE(graph.Initialize(scene.binding) && graph.SetParameters(scene.values.View()));
    REQUIRE(Ask(graph, MainKey(1)));
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    const auto evaluate = [&]() noexcept {
        return graph.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
    };
    REQUIRE(graph.Update(step) && evaluate());
    REQUIRE(ShowsX(graph, MainKey(1), 7.0f));

    // 이벤트를 처음 모을 때 할당한다.
    RandomStream random(1);
    AnimationGraphEventStep events{random};
    step.events = &events;
    failing.FailOnAttempt(1);
    const bool updated = graph.Update(step).IsOk();
    failing.DisableFailure();
    REQUIRE(!updated);
    CHECK(evaluate().Error() == ErrorCode::NotReady &&
          IsState(graph, MainKey(1), State::NotEvaluated));
    REQUIRE(graph.Update(step) && evaluate());
    CHECK(ShowsX(graph, MainKey(1), 7.0f));
}

// --- 노드의 종류 ---

TEST(AnimationGraphPoseCapture_AdditivePosesStandOnTheReference) {
    for (const bool meshSpace : {false, true}) {
        PlayScene scene;
        const FrameRate rate = FrameRate::TryCreate(1, 1).Value();
        REQUIRE(scene.ready &&
                scene.clips.AddClip(rate, Root, Vec3::Zero(), Vec3(1.0f, 2.0f, 3.0f),
                                    Quat(0.0f, 0.0f, 0.70710678f, 0.70710678f)) &&
                scene.clips.AddClip(rate, Child, Vec3(0.0f, 10.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f),
                                    Quat(0.6f, 0.0f, 0.0f, 0.8f)) &&
                scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f) &&
                scene.clips.AddCurve(1, "Smile", 3.0f, 3.0f));
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {scene.t.Constant(0.25f)});
        (void)scene.PlayClip(0);
        (void)scene.t.Pose(
            meshSpace ? AnimationMakeMeshAdditiveNodeKey : AnimationMakeAdditiveNodeKey, {4, 5}, {},
            {}, meshSpace ? AnimationPoseSpace::MeshAdditive : AnimationPoseSpace::LocalAdditive);
        (void)scene.PlayClip(0);
        (void)scene.PlayClip(1);
        REQUIRE(scene.Start());
        MarkPrograms(scene);
        const Key key = MainKey(3);
        REQUIRE(Ask(*scene.graph, key) && scene.Update(0.5) && scene.Evaluate());
        REQUIRE(IsState(*scene.graph, key, State::Captured));

        // 기준 자세에 가중 1로 더한 것이다. 더하는 노드의 가중과 상관없다.
        const Span<const uint16> bones = scene.clips.required.Evaluate();
        Array<Transform3f> base(scene.Memory());
        Array<Transform3f> additive(scene.Memory());
        Array<Transform3f> expected(scene.Memory());
        Array<Transform3f> component(scene.Memory());
        scene.EvaluateClip(0, 0.5, base);
        scene.EvaluateClip(1, 0.5, additive);
        REQUIRE(expected.TryResize(PlayBoneCount) && component.TryResize(PlayBoneCount));
        if (meshSpace) {
            ConvertToMeshRotation(scene.clips.bones, base.View(), bones);
            ConvertToMeshRotation(scene.clips.bones, additive.View(), bones);
        }

        ConvertToAdditive(additive.View(), base.View(), bones);
        ResetToReferencePose(scene.clips.bones, bones, expected.View());
        AccumulateAdditive(scene.clips.bones, expected.View(), additive.View(), 1.0f,
                           meshSpace ? AdditiveType::MeshSpaceRotation : AdditiveType::LocalSpace,
                           bones);
        FillComponentSpace(scene.clips.bones, expected.View(), bones, component.View());
        const AnimationCapturedPose& pose = *scene.graph->DebugCapturedPose(key);
        for (const uint16 bone : bones) {
            const Vec3 difference = pose.component[bone].translation - component[bone].translation;
            CHECK(Near(difference.x, 0.0f, PlayTolerance) &&
                  Near(difference.y, 0.0f, PlayTolerance) &&
                  Near(difference.z, 0.0f, PlayTolerance));
        }

        CHECK(pose.component[Tip].translation.y > 1.0f);
        // 커브는 차이값이다.
        CHECK(Near(pose.curves.Get(scene.N("Smile")), 2.0f, PlayTolerance));
    }
}

TEST(AnimationGraphPoseCapture_SavedPoses) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(4.0f) && scene.AddHold(10.0f));
    const AnimationValueRef half = scene.t.Constant(0.5f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, half);
    (void)scene.UsePose(6);
    (void)scene.Blend(4, 5, half);
    (void)scene.UsePose(6);
    (void)scene.PlayClip(1);
    (void)scene.SavePose(7);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    MarkPrograms(scene);
    const Key keys[] = {MainKey(2), MainKey(3), MainKey(4), MainKey(6)};
    REQUIRE(Ask(*scene.graph, keys));
    CHECK(Near(scene.Slide(0.125), 5.5f, PlayTolerance));
    CHECK(ShowsX(*scene.graph, keys[0], 4.0f) && ShowsX(*scene.graph, keys[1], 7.0f) &&
          ShowsX(*scene.graph, keys[2], 4.0f) && ShowsX(*scene.graph, keys[3], 4.0f));
    CHECK(scene.BuffersAreFree());
}

// 부르는 노드, 불린 그래프의 입력 pose, 레이어의 그래프다.
TEST(AnimationGraphPoseCapture_CalledGraphs) {
    LayerScene scene;
    const uint32 pass = scene.TakePassGraph();
    REQUIRE(scene.AddHold(4.0f));
    const uint32 clip = scene.LastClip();
    scene.AddOutput();
    (void)scene.CallGraph(pass, "Pass", {CallInput{"Base", 2}});
    (void)scene.PlayClip(clip);
    REQUIRE(scene.Start());
    MarkPrograms(scene);
    const Key keys[] = {MainKey(1), Key{scene.N("Pass"), HashOf(1), 0},
                        Key{scene.N("Pass"), HashOf(1), 1}};
    REQUIRE(Ask(*scene.graph, keys));
    CHECK(Near(scene.Step(0.125), 4.0f, PlayTolerance));
    for (const Key& key : keys) {
        CHECK(ShowsX(*scene.graph, key, 4.0f));
    }
}

TEST(AnimationGraphPoseCapture_FollowsChangedLayers) {
    LayerScene scene;
    const uint32 calm = scene.TakeHold(4.0f);
    const uint32 fast = scene.TakeHold(10.0f);
    REQUIRE(scene.StartLayer(calm));
    MarkPrograms(scene);
    const Key keys[] = {MainKey(1), Key{scene.N(Upper), HashOf(1), 1},
                        Key{scene.N(Upper), HashOf(2), 1}};
    REQUIRE(Ask(*scene.graph, keys));
    CHECK(Near(scene.Step(0.125), 4.0f, PlayTolerance));
    CHECK(ShowsX(*scene.graph, keys[0], 4.0f) && ShowsX(*scene.graph, keys[1], 4.0f) &&
          IsState(*scene.graph, keys[2], State::NotEvaluated));
    REQUIRE(scene.SetLayer(Upper, fast));
    CHECK(Near(scene.Step(0.125), 10.0f, PlayTolerance));
    CHECK(ShowsX(*scene.graph, keys[0], 10.0f) &&
          IsState(*scene.graph, keys[1], State::NotEvaluated) &&
          ShowsX(*scene.graph, keys[2], 10.0f));
}

// --- 상태 기계 ---

// 0 출력, 1 상태 기계, 2·3 두 상태, 4 전이 그래프의 섞기, 5·6 전이 그래프가 받는 두 자세다.
struct WatchedMachine : MachineScene {
    WatchedMachine() noexcept {
        toB = Switch("ToB");
        const uint32 a = Hold("A", 0.0f);
        const uint32 b = Hold("B", 8.0f);
        const uint32 there = machine.Go(a, b, toB, WithGraph());
        toA = Switch("ToA");
        (void)machine.Go(b, a, toA);
        AddStates();
        Crossfade(there);
        started = Start();
        CHECK(started);
        if (started) {
            MarkPrograms(*this);
        }
    }

    AnimationValueRef toB;
    AnimationValueRef toA;
    bool started = false;
};

TEST(AnimationGraphPoseCapture_TransitionGraphs) {
    WatchedMachine scene;
    REQUIRE(scene.started);
    const Key keys[] = {MainKey(1), MainKey(2), MainKey(3), MainKey(4), MainKey(5), MainKey(6)};
    REQUIRE(Ask(*scene.graph, keys));
    CHECK(Near(scene.Step(0.25), 0.0f, PlayTolerance));
    CHECK(ShowsX(*scene.graph, keys[0], 0.0f) && ShowsX(*scene.graph, keys[1], 0.0f));
    for (usize index = 2; index < 6; ++index) {
        CHECK(IsState(*scene.graph, keys[index], State::NotEvaluated));
    }

    scene.On(scene.toB);
    const float x = scene.Step(0.25);
    CHECK(x > 0.0f && x < 8.0f);
    CHECK(ShowsX(*scene.graph, keys[0], x) && ShowsX(*scene.graph, keys[1], 0.0f) &&
          ShowsX(*scene.graph, keys[2], 8.0f) && ShowsX(*scene.graph, keys[3], x));
    CHECK(ShowsX(*scene.graph, keys[4], 0.0f) && ShowsX(*scene.graph, keys[5], 8.0f));
}

// 같은 전이가 두 번 쌓이면 그 그래프를 두 번 평가한다. 뒤의 것이 남는다.
TEST(AnimationGraphPoseCapture_RepeatedTransitionKeepsTheLast) {
    WatchedMachine scene;
    REQUIRE(scene.started);
    const Key keys[] = {MainKey(4), MainKey(5), MainKey(6)};
    CHECK(Near(scene.Step(0.25), 0.0f, PlayTolerance));
    scene.On(scene.toB);
    const float first = scene.Step(0.25);
    scene.Off(scene.toB);
    scene.On(scene.toA);
    // 돌아가는 전이는 0.25초에 끝난다. 끝나기 전에 다시 간다.
    (void)scene.Step(0.125);
    scene.Off(scene.toA);
    scene.On(scene.toB);
    REQUIRE(Ask(*scene.graph, keys));
    const float x = scene.Step(0.0625);
    CHECK(first > 0.0f && x > 0.0f && x < 8.0f);
    REQUIRE(IsState(*scene.graph, keys[1], State::Captured));
    // 마지막 전이의 출발은 앞의 전이들을 섞은 자세라 A의 0이 아니다.
    CHECK(scene.graph->DebugCapturedPose(keys[1])->component[Child].translation.x > PlayTolerance);
    CHECK(ShowsX(*scene.graph, keys[0], x) && ShowsX(*scene.graph, keys[2], 8.0f));
}

// --- 본과 메모리 ---

TEST(AnimationGraphPoseCapture_OnlyTheEvaluatedBones) {
    MixScene scene;
    REQUIRE(scene.started && scene.Update(0.125));
    RequiredBones required(scene.Memory());
    const uint16 last[] = {Child};
    REQUIRE(BuildBoneChains(scene.clips.bones, last, required) && Ask(*scene.graph, MainKey(1)));
    REQUIRE(scene.graph->Evaluate(required, scene.pose, scene.poseChannels));
    REQUIRE(IsState(*scene.graph, MainKey(1), State::Captured));
    const AnimationCapturedPose& pose = *scene.graph->DebugCapturedPose(MainKey(1));
    CHECK(pose.component.Size() == PlayBoneCount && pose.bones.Size() == 2 &&
          pose.bones[0] == Root && pose.bones[1] == Child);
    CHECK(Near(pose.component[Child].translation.x, 7.0f, PlayTolerance));
}

bool SameBits(const Transform3f& a, const Transform3f& b) noexcept {
    return a.translation == b.translation && a.rotation == b.rotation && a.scale == b.scale;
}

// 자리를 하나씩 잡지 못해도 캐릭터의 자세와 커브는 부탁이 없는 것과 bit까지 같다.
TEST(AnimationGraphPoseCapture_NeverChangesTheResult) {
    constexpr uint64 MaxAttempts = 256;
    MixScene scene;
    REQUIRE(scene.started && scene.Update(0.125) && scene.Evaluate());
    const Key keys[] = {MainKey(0), MainKey(1), MainKey(2), MainKey(3)};
    NFailAllocator failing(scene.Memory());
    bool complete = false;
    uint64 failures = 0;
    for (uint64 attempt = 0; attempt < MaxAttempts && !complete; ++attempt) {
        AnimationGraphInstance graph(failing);
        REQUIRE(graph.Initialize(scene.binding) && graph.SetParameters(scene.values.View()));
        AnimationGraphStep step;
        step.deltaSeconds = 0.125;
        Pose pose(scene.Memory());
        PoseChannels channels(scene.Memory());
        REQUIRE(pose.Reset(scene.clips.bones) && graph.Update(step));
        // 버퍼의 자리를 먼저 잡아, 뒤에는 남기는 데만 할당한다.
        for (uint32 warm = 0; warm < 8; ++warm) {
            REQUIRE(graph.Evaluate(scene.clips.required, pose, channels));
        }

        REQUIRE(Ask(graph, keys));
        failing.FailOnAttempt(attempt + 1);
        const auto evaluated = graph.Evaluate(scene.clips.required, pose, channels);
        complete = failing.Attempts() <= attempt;
        failing.DisableFailure();
        REQUIRE(evaluated);
        for (uint16 bone = 0; bone < PlayBoneCount; ++bone) {
            CHECK(SameBits(pose.Local()[bone], scene.pose.Local()[bone]));
        }

        REQUIRE(channels.curves.Size() == scene.poseChannels.curves.Size());
        CHECK(channels.curves.Get(scene.N("Smile")) ==
              scene.poseChannels.curves.Get(scene.N("Smile")));
        uint32 missing = 0;
        for (const Key& key : keys) {
            CHECK(graph.DebugCapturedPose(key) != nullptr);
            missing += IsState(graph, key, State::Captured) ? 0u : 1u;
        }

        // 그 노드 하나만 없고, 다음 평가에는 있다.
        CHECK(missing == (complete ? 0u : 1u));
        failures += complete ? 0u : 1u;
        REQUIRE(graph.Evaluate(scene.clips.required, pose, channels));
        CHECK(ShowsX(graph, keys[0], 7.0f) && ShowsX(graph, keys[1], 7.0f) &&
              ShowsX(graph, keys[2], 4.0f) && ShowsX(graph, keys[3], 10.0f));
    }

    CHECK(complete && failures > 0);
}

TEST(AnimationGraphPoseCapture_AskingMayFail) {
    MixScene scene;
    REQUIRE(scene.started);
    NFailAllocator failing(scene.Memory());
    AnimationGraphInstance graph(failing);
    REQUIRE(graph.Initialize(scene.binding) && graph.SetParameters(scene.values.View()));
    const Key key = MainKey(1);
    bool asked = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < 16 && !asked; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto result = graph.DebugCapturePoses(Span<const Key>(&key, 1));
        failing.DisableFailure();
        asked = result.IsOk();
        failures += asked ? 0u : 1u;
        CHECK(asked ? result.Value() : result.Error() == ErrorCode::OutOfMemory);
        CHECK((graph.DebugCapturedPose(key) != nullptr) == asked);
    }

    CHECK(asked && failures > 0);
}

} // namespace animation_graph_pose_capture_tests

#endif // ROCKS_WITH_EDITOR_DATA
