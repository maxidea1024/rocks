#include "AnimationGraphLayerTestScene.h"

// 바꾼 레이어를 앞의 자세와 잇는 관성, 동기 그룹, 물러난 자료, 할당이다(Docs/Design/AnimationGraph
// 19.8, 19.10절). 시간은 모두 이진 소수다.
namespace animation_graph_layer_blend_tests {

using namespace animation_graph_play_test;

inline constexpr uint64 MaxLayerAttempts = 1024;
inline constexpr float LayerBlend = 0.25f;

// --- 관성 ---

TEST(AnimationGraphLayer_AsksForAnInertialBlend) {
    LayerScene scene;
    REQUIRE(scene.AddProfile("Fast", 0.5f));
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(idle, {LayerBlend, "Fast"}) && scene.Update(0.125));
    // 레이어만 있어도 컴포넌트가 처음부터 자세를 기억한다.
    CHECK(scene.graph->UsesComponentInertia() && scene.binding->Warnings().IsEmpty());
    CHECK(scene.graph->InertialRequests().IsEmpty());
    REQUIRE(scene.SetLayer(Upper, rifle));
    CHECK(scene.graph->InertialRequests().IsEmpty());
    REQUIRE(scene.Update(0.125));
    REQUIRE(scene.graph->InertialRequests().Size() == 1);
    const AnimationInertialRequest& request = scene.graph->InertialRequests()[0];
    CHECK(request.seconds == LayerBlend && request.boneProfile == scene.N("Fast"));
    CHECK(!request.fromComposition);
    // 한 번만 부탁한다.
    scene.graph->ClearInertialRequests();
    REQUIRE(scene.Update(0.125));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

TEST(AnimationGraphLayer_MissingProfilesWarn) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(idle, {LayerBlend, "None such"}) && scene.Update(0.125));
    REQUIRE(scene.binding->Warnings().Size() == 1);
    CHECK(scene.binding->Warnings()[0].kind == AnimationGraphWarningKind::MissingBlendProfile);
    REQUIRE(scene.SetLayer(Upper, rifle) && scene.Update(0.125));
    REQUIRE(scene.graph->InertialRequests().Size() == 1);
    CHECK(scene.graph->InertialRequests()[0].boneProfile.IsNone());
}

TEST(AnimationGraphLayer_ZeroDurationCuts) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(idle) && scene.Update(0.125));
    CHECK(!scene.graph->UsesComponentInertia());
    REQUIRE(scene.SetLayer(Upper, rifle));
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

// 보이지 않던 레이어는 바로 바뀌고, 나중에 보일 때도 부탁하지 않는다.
TEST(AnimationGraphLayer_HiddenLayersCut) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    const AnimationValueRef weight = scene.Amount("Weight", 0.0f);
    scene.AddOutput();
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(0);
    (void)scene.Layer(idle, Upper, {}, {}, {LayerBlend, {}});
    REQUIRE(scene.Start() && scene.Update(0.125));
    REQUIRE(scene.SetLayer(Upper, rifle) && scene.Update(0.125));
    scene.Set(weight, 1.0f);
    CHECK(Near(scene.Slide(0.125), 5.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());

    // 바꾼 갱신에 보이지 않게 된 것도 나중에 부탁하지 않는다.
    REQUIRE(scene.SetLayer(Upper, idle));
    scene.Set(weight, 0.0f);
    REQUIRE(scene.Update(0.125));
    scene.Set(weight, 1.0f);
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

// 안쪽의 레이어가 부탁한 것도 바깥으로 나간다.
TEST(AnimationGraphLayer_InnerLayersBlend) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    scene.AddOutput();
    (void)scene.Layer(idle, "In", {}, {}, {LayerBlend, {}});
    const uint32 nested = scene.TakeGraph();
    scene.AddOutput();
    (void)scene.CallGraph(nested, "Outer");
    REQUIRE(scene.Start() && scene.Update(0.125));
    CHECK(scene.graph->UsesComponentInertia());
    REQUIRE(scene.SetLayer("Outer/In", rifle) && scene.Update(0.125));
    CHECK(scene.graph->InertialRequests().Size() == 1);
}

// 0.125초를 갱신하고 path의 레이어를 바꾼 다음 갱신이 어디에서 실패해도, 그 뒤의 갱신이 관성을
// 부탁하고 바깥의 입력은 이어지는지다. 자세는 1초에 0에서 8로 가는 바깥의 입력이다.
void CheckFailedPlacing(LayerScene& scene, StringView path, uint32 graph) noexcept {
    const auto layer = scene.BindCalled(graph);
    NFailAllocator failing(scene.Memory());
    bool updated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxLayerAttempts && !updated; ++attempt) {
        auto made = SharedPtr<AnimationGraphInstance>::TryMake(scene.Memory(), failing);
        REQUIRE(made && made.Value()->Initialize(scene.binding));
        scene.graph = Move(made.Value());
        REQUIRE(scene.Update(0.125) && scene.Put(path, layer).IsAccepted());
        failing.FailOnAttempt(attempt);
        updated = scene.Update(0.125);
        failing.DisableFailure();
        failures += updated ? 0 : 1;
        // 실패한 갱신이 이미 부탁했더라도 다음 갱신이 부탁한다.
        if (!updated) {
            scene.graph->ClearInertialRequests();
            REQUIRE(scene.Update(0.125));
        }

        CHECK(scene.graph->InertialRequests().Size() == 1);
        CHECK(scene.graph->RetiredLayers().Size() == 1);
        REQUIRE(scene.Evaluate());
        // 실패한 갱신도 입력을 진행했을 수 있다. 처음으로 돌아가지는 않는다.
        CHECK(scene.X() > 2.0f - PlayTolerance && scene.BuffersAreFree());
        CHECK(!updated || Near(scene.X(), 2.0f, PlayTolerance));
        scene.graph.Reset();
    }

    CHECK(updated && failures > 0);
}

TEST(AnimationGraphLayer_BlendsAfterAFailedUpdate) {
    LayerScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const uint32 pass = scene.TakePassGraph();
    // 상태 기계는 부탁한 뒤에도 할당한다.
    const uint32 states = scene.TakeStatePassGraph();
    scene.AddOutput();
    (void)scene.Layer(pass, Upper, {{"Base", 2}}, {}, {LayerBlend, {}});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CheckFailedPlacing(scene, Upper, states);
}

TEST(AnimationGraphLayer_InnerLayersBlendAfterAFailedUpdate) {
    LayerScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const uint32 pass = scene.TakePassGraph();
    const uint32 states = scene.TakeStatePassGraph();
    scene.AddOutput();
    (void)scene.Layer(pass, "In", {{"Base", 2}}, {}, {LayerBlend, {}});
    (void)scene.InputPose("Base");
    const uint32 nested = scene.TakeGraph();
    scene.AddOutput();
    (void)scene.Layer(nested, Upper, {{"Base", 2}});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CheckFailedPlacing(scene, "Upper/In", states);
}

// --- 동기 그룹 ---

// 새 레이어의 클립이 옛 레이어가 있던 마커에서 이어 간다.
TEST(AnimationGraphLayer_SyncGroupsContinue) {
    LayerScene scene;
    PlayOptions synced;
    synced.syncMethod = AnimationSyncMethod::Group;
    synced.syncGroup = "Feet";
    const uint32 walk = scene.TakeSlider(synced);
    const uint32 run = scene.TakeSlider(synced);
    REQUIRE(scene.clips.AddMarker(0, "L", 0.0f) && scene.clips.AddMarker(0, "R", 0.5f) &&
            scene.clips.AddMarker(1, "L", 0.0f) && scene.clips.AddMarker(1, "R", 0.25f));
    REQUIRE(scene.StartLayer(walk));
    CHECK(Near(scene.Slide(0.5), 4.0f, PlayTolerance));
    REQUIRE(scene.SetLayer(Upper, run));
    // R에서 0.125초를 더 간다.
    CHECK(Near(scene.Slide(0.125), 3.0f, PlayTolerance));
    scene.graph->ReleaseRetiredLayers();
    REQUIRE(scene.ResetLayer(Upper));
    // R과 다음 L 사이의 1/6이다.
    CHECK(Near(scene.Slide(0.125), 8.0f * (0.5f + 0.5f / 6.0f + 0.125f), PlayTolerance));
}

// 클립을 쥔 마지막 것이 사라지면 released가 참이 된다.
struct ClipOwner {
    explicit ClipOwner(bool& flag) noexcept : released(flag) {
    }

    ~ClipOwner() noexcept {
        released = true;
    }

    bool& released;
};

// clip을 재생하는 graph의 복사본이다. 그 클립은 복사본만 쥔다. 장면의 그래프는 모두 같은 클립
// 목록을 가지므로 나머지 클립은 원본과 함께 쓴다.
SharedPtr<const AnimationGraphBinding> BindOwned(LayerScene& scene, uint32 graph, uint32 clip,
                                                 bool& released) noexcept {
    const AnimationGraphData& source = *scene.calledData[graph];
    auto copy = SharedPtr<AnimationGraphData>::TryMake(scene.Memory(), scene.Memory());
    auto owner = SharedPtr<ClipOwner>::TryMake(scene.Memory(), released);
    CHECK(copy && owner);
    if (!copy || !owner) {
        return {};
    }

    AnimationGraphData& data = *copy.Value();
    data.program = source.program;
    data.skeleton = source.skeleton;
    const bool copied = data.clips.TryAppend(source.clips.View()) && clip < data.clips.Size();
    CHECK(copied);
    if (!copied) {
        return {};
    }

    data.clips[clip].data =
        SharedPtr<const AnimationClipData>(owner.Value(), source.clips[clip].data.Get());
    auto made =
        scene.BindData(SharedPtr<const AnimationGraphData>(Move(copy.Value())), scene.Memory());
    CHECK(made);
    return made ? Move(made.Value()) : SharedPtr<const AnimationGraphBinding>();
}

// 끼운 갱신이 실패한 뒤에는 물러난 연결을 놓았을 수 있다. 그룹이 클립을 쥐고 이어 간다.
TEST(AnimationGraphLayer_SyncGroupsKeepTheOldClip) {
    LayerScene scene;
    PlayOptions synced;
    synced.syncMethod = AnimationSyncMethod::Group;
    synced.syncGroup = "Feet";
    const uint32 walk = scene.TakeSlider(synced);
    const uint32 run = scene.TakeSlider(synced);
    REQUIRE(scene.clips.AddMarker(0, "L", 0.0f) && scene.clips.AddMarker(0, "R", 0.5f) &&
            scene.clips.AddMarker(1, "L", 0.0f) && scene.clips.AddMarker(1, "R", 0.25f));
    REQUIRE(scene.StartLayer(walk, {LayerBlend, {}}));
    NFailAllocator failing(scene.Memory());
    auto made = SharedPtr<AnimationGraphInstance>::TryMake(scene.Memory(), failing);
    REQUIRE(made && made.Value()->Initialize(scene.binding));
    scene.graph = Move(made.Value());
    bool released = false;
    REQUIRE(scene.Put(Upper, BindOwned(scene, run, 1, released)).IsAccepted());
    // R에서 0.125초를 더 간 지점이다.
    CHECK(Near(scene.Slide(0.375), 3.0f, PlayTolerance));
    REQUIRE(scene.ResetLayer(Upper));
    // 관성을 부탁하며 할당한다. 아직 아무것도 진행하지 않았다.
    failing.FailOnAttempt(1);
    REQUIRE(!scene.Update(0.125));
    failing.DisableFailure();
    scene.graph->ReleaseRetiredLayers();
    CHECK(!released);
    // R과 다음 L 사이의 1/6이다.
    CHECK(Near(scene.Slide(0.125), 8.0f * (0.5f + 0.5f / 6.0f + 0.125f), PlayTolerance));
    CHECK(released);
}

// 다시 쓰이지 않는 그룹이 물러난 클립을 계속 쥐지 않는다.
TEST(AnimationGraphLayer_OldSyncGroupsReleaseTheirClip) {
    LayerScene scene;
    PlayOptions synced;
    synced.syncMethod = AnimationSyncMethod::Group;
    synced.syncGroup = "Feet";
    const uint32 walk = scene.TakeSlider(synced);
    const uint32 idle = scene.TakeHold(1.0f);
    REQUIRE(scene.clips.AddMarker(0, "L", 0.0f) && scene.clips.AddMarker(0, "R", 0.5f));
    REQUIRE(scene.StartLayer(idle));
    bool released = false;
    REQUIRE(scene.Put(Upper, BindOwned(scene, walk, 0, released)).IsAccepted());
    REQUIRE(scene.Update(0.125) && scene.ResetLayer(Upper) && scene.Update(0.125));
    CHECK(!released);
    scene.graph->ReleaseRetiredLayers();
    CHECK(released);
}

// --- 물러난 자료 ---

// 물러난 연결이 마지막 이벤트의 클립을 쥔다.
TEST(AnimationGraphLayer_RetiredLayersKeepTheirClips) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.clips.AddEvent(0, 0.0f, 1.0f) && scene.StartLayer(idle));
    REQUIRE(scene.UpdateEvents(0.125) == 1);
    const void* const source = scene.graph->Events()[0].source;
    REQUIRE(scene.SetLayer(Upper, rifle));
    CHECK(scene.graph->Events().Size() == 1 && scene.graph->Events()[0].source == source);
    CHECK(scene.UpdateEvents(0.125) == 0);
    REQUIRE(scene.graph->RetiredLayers().Size() == 1);
    CHECK(scene.graph->RetiredLayers()[0]->Data().clips[0].data.Get() == source);
    // 같은 그래프가 다시 물러나도 한 번만 있다.
    REQUIRE(scene.ResetLayer(Upper) && scene.Update(0.125));
    REQUIRE(scene.SetLayer(Upper, rifle) && scene.Update(0.125));
    CHECK(scene.graph->RetiredLayers().Size() == 2);
}

// --- 할당 ---

TEST(AnimationGraphLayer_FailedChangesKeepTheOldLayer) {
    LayerScene scene;
    const uint32 walk = scene.TakeSlider();
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(walk));
    const auto layer = scene.BindCalled(rifle);
    NFailAllocator failing(scene.Memory());
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    step.deltaSeconds = 0.0;
    REQUIRE(instance.Update(step));
    bool changed = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxLayerAttempts && !changed; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto set = instance.SetLayer(scene.N(Upper), layer);
        failing.DisableFailure();
        changed = set.IsOk();
        failures += changed ? 0 : 1;
        CHECK(changed ? set.Value().IsAccepted() : set.Error() == ErrorCode::OutOfMemory);
        REQUIRE(instance.Update(step));
        const AnimationGraphBinding* const running = instance.FindGraph(scene.N(Upper));
        REQUIRE(running != nullptr);
        CHECK(&running->Data() == scene.calledData[changed ? rifle : walk].Get());
        CHECK(instance.RetiredLayers().Size() == (changed ? 1u : 0u));
    }

    CHECK(changed && failures > 2);
}

// 자리는 SetLayer가 모두 잡는다.
TEST(AnimationGraphLayer_PlacingDoesNotAllocate) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    REQUIRE(scene.AddHold(5.0f));
    const uint32 leaf = scene.TakeClipGraph(scene.LastClip());
    scene.AddOutput();
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.CallGraph(leaf, "A");
    (void)scene.CallGraph(leaf, "B");
    const uint32 pair = scene.TakeGraph();
    REQUIRE(scene.StartLayer(idle));
    const auto layer = scene.BindCalled(pair);
    NFailAllocator failing(scene.Memory());
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    REQUIRE(instance.Update(step) && instance.SetLayer(scene.N(Upper), layer));
    failing.FailFromAttempt(1);
    const bool updated = instance.Update(step).IsOk();
    const uint64 attempts = failing.Attempts();
    failing.DisableFailure();
    CHECK(updated && attempts == 0);
    REQUIRE(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
    CHECK(Near(scene.X(), 5.0f, PlayTolerance));
}

} // namespace animation_graph_layer_blend_tests
